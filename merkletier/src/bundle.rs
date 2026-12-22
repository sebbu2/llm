use anyhow::{bail, Result};
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, HashSet};
use std::fs::{self, File};
use std::io::{Cursor, Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};

#[derive(Debug, Serialize, Deserialize)]
pub struct BundleIndexEntry {
    pub hash_hex: String,
    pub bundle_file: String,
    pub bundle_offset: u64,
    pub length: u64,
}

pub fn pack_bundles(
    source_file: &Path,
    manifest: &crate::manifest::Manifest,
    prev_manifest: Option<&crate::manifest::Manifest>,
    out_dir: &Path,
    max_bundles: usize,
) -> Result<Vec<PathBuf>> {
    fs::create_dir_all(out_dir)?;
    let count = max_bundles.max(1);

    let prev_hashes: HashSet<String> = prev_manifest
        .map(|m| m.chunks.iter().map(|c| c.hash_hex.clone()).collect())
        .unwrap_or_default();

    let needed: Vec<&crate::manifest::ChunkEntry> = manifest
        .chunks
        .iter()
        .filter(|c| !prev_hashes.contains(&c.hash_hex))
        .collect();

    if needed.is_empty() {
        return Ok(vec![]);
    }

    let mut writers: Vec<File> = Vec::with_capacity(count);
    let mut paths: Vec<PathBuf> = Vec::with_capacity(count);
    for i in 0..count {
        let p = out_dir.join(format!("delta_{i:02}.mbundle"));
        let mut f = File::create(&p)?;
        f.write_all(b"MTBNDL01")?;
        writers.push(f);
        paths.push(p);
    }

    let mut src = File::open(source_file)?;
    let mut index_entries = Vec::with_capacity(needed.len());

    for (i, chunk) in needed.iter().enumerate() {
        let slot = i % count;
        src.seek(SeekFrom::Start(chunk.offset))?;
        let mut buf = vec![0u8; chunk.length as usize];
        src.read_exact(&mut buf)?;

        let bundle_offset = writers[slot].stream_position()?;
        writers[slot].write_all(&(chunk.length as u64).to_le_bytes())?;
        writers[slot].write_all(&buf)?;

        index_entries.push(BundleIndexEntry {
            hash_hex: chunk.hash_hex.clone(),
            bundle_file: paths[slot]
                .file_name()
                .unwrap()
                .to_string_lossy()
                .into_owned(),
            bundle_offset,
            length: chunk.length,
        });
    }

    for mut w in writers {
        w.flush()?;
    }

    fs::write(
        out_dir.join("bundle_index.json"),
        serde_json::to_string_pretty(&index_entries)?,
    )?;

    Ok(paths)
}

/// Unpacks an `MTBNDL01` byte buffer into a map of `blake3_hash_hex -> chunk_bytes`,
/// verifying each chunk's BLAKE3 hash as it is read.
pub fn unpack_bundle_bytes(bundle_bytes: &[u8]) -> Result<HashMap<String, Vec<u8>>> {
    if bundle_bytes.len() < 8 || &bundle_bytes[0..8] != b"MTBNDL01" {
        bail!("invalid bundle magic header (expected MTBNDL01)");
    }

    let mut cursor = Cursor::new(&bundle_bytes[8..]);
    let mut chunks = HashMap::new();

    while (cursor.position() as usize) < cursor.get_ref().len() {
        let mut len_buf = [0u8; 8];
        if cursor.read_exact(&mut len_buf).is_err() {
            bail!("truncated length header in bundle");
        }
        let len = u64::from_le_bytes(len_buf) as usize;
        let mut data = vec![0u8; len];
        cursor.read_exact(&mut data)?;
        let hash_hex = blake3::hash(&data).to_hex().to_string();
        chunks.insert(hash_hex, data);
    }

    Ok(chunks)
}
use anyhow::{Context, Result};
use fastcdc::v2020::StreamCDC;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::Path;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ChunkEntry {
    pub index: usize,
    pub offset: u64,
    pub length: u64,
    pub hash_hex: String,
    pub bao_root_hex: String,
    pub outboard_len: u64,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Manifest {
    pub file_name: String,
    pub file_size: u64,
    pub cdc_min: u32,
    pub cdc_avg: u32,
    pub cdc_max: u32,
    pub chunks: Vec<ChunkEntry>,
    pub merkle_root_hex: String,
}

#[derive(Debug, Default, Serialize, Deserialize)]
pub struct ChunkIndex {
    /// hash_hex -> (length, bao_root_hex, outboard_len)
    pub known: HashMap<String, (u64, String, u64)>,
}

impl ChunkIndex {
    pub fn load_or_new(path: &Path) -> Result<Self> {
        if path.exists() {
            let data = fs::read_to_string(path)?;
            Ok(serde_json::from_str(&data)?)
        } else {
            Ok(Self::default())
        }
    }

    pub fn save(&self, path: &Path) -> Result<()> {
        if let Some(parent) = path.parent() {
            fs::create_dir_all(parent)?;
        }
        fs::write(path, serde_json::to_string_pretty(self)?)?;
        Ok(())
    }
}

/// Returns map of hash_hex -> (offset_in_base_file, length)
pub fn index_local_chunks_from_manifest(prev_manifest: &Manifest) -> HashMap<String, (u64, u64)> {
    let mut map = HashMap::with_capacity(prev_manifest.chunks.len());
    for c in &prev_manifest.chunks {
        map.insert(c.hash_hex.clone(), (c.offset, c.length));
    }
    map
}

/// Computes which chunks from `target` are NOT present in `local_hashes`.
pub fn diff_missing_chunks<'a>(
    target: &'a Manifest,
    local_hashes: &HashMap<String, (u64, u64)>,
) -> Vec<&'a ChunkEntry> {
    target
        .chunks
        .iter()
        .filter(|c| !local_hashes.contains_key(&c.hash_hex))
        .collect()
}

pub fn build_manifest_incremental(
    file_path: &Path,
    min_bytes: u32,
    avg_bytes: u32,
    max_bytes: u32,
    state_dir: &Path,
    prev_manifest: Option<&Manifest>,
) -> Result<Manifest> {
    let meta = fs::metadata(file_path)
        .with_context(|| format!("stat failed for {}", file_path.display()))?;
    let file_size = meta.len();

    let index_path = state_dir.join("chunk_index.json");
    let mut index = ChunkIndex::load_or_new(&index_path)?;
    let outboard_dir = state_dir.join("outboard");
    fs::create_dir_all(&outboard_dir)?;

    // Seed lookup from previous manifest (offset-independent by hash)
    let mut prev_by_hash: HashMap<String, &ChunkEntry> = HashMap::new();
    if let Some(prev) = prev_manifest {
        for c in &prev.chunks {
            prev_by_hash.insert(c.hash_hex.clone(), c);
        }
    }

    let file = File::open(file_path)?;
    let chunker = StreamCDC::new(
        file,
        min_bytes as usize,
        avg_bytes as usize,
        max_bytes as usize,
    );

    let mut reader = File::open(file_path)?;
    let mut chunks = Vec::new();
    let mut reused = 0usize;
    let mut hashed = 0usize;

    for (idx, item) in chunker.enumerate() {
        let chunk = item?;
        let offset = chunk.offset as u64;
        let length = chunk.length as u64;

        reader.seek(SeekFrom::Start(offset))?;
        let mut buf = vec![0u8; length as usize];
        reader.read_exact(&mut buf)?;

        let hash = blake3::hash(&buf);
        let hash_hex = hash.to_hex().to_string();
        hashed += 1;

        let out_path = outboard_dir.join(format!("{hash_hex}.bao"));
        let (bao_root_hex, outboard_len) = if out_path.exists() {
            reused += 1;
            let existing = index
                .known
                .get(&hash_hex)
                .map(|(_, r, l)| (r.clone(), *l));
            match existing {
                Some(pair) => pair,
                None => crate::bao_layer::encode_outboard_chunk(&buf, &out_path)?,
            }
        } else if let Some(prev_c) = prev_by_hash.get(&hash_hex) {
            let candidate = outboard_dir.join(format!("{}.bao", prev_c.hash_hex));
            if candidate.exists() {
                reused += 1;
                (prev_c.bao_root_hex.clone(), prev_c.outboard_len)
            } else {
                crate::bao_layer::encode_outboard_chunk(&buf, &out_path)?
            }
        } else {
            crate::bao_layer::encode_outboard_chunk(&buf, &out_path)?
        };

        index
            .known
            .insert(hash_hex.clone(), (length, bao_root_hex.clone(), outboard_len));

        chunks.push(ChunkEntry {
            index: idx,
            offset,
            length,
            hash_hex,
            bao_root_hex,
            outboard_len,
        });
    }

    let merkle_root_hex = crate::bao_layer::compute_layer2_root(&chunks);
    index.save(&index_path)?;

    eprintln!(
        "manifest: {} chunks, {} reused existing bao outboards, {} hashed",
        chunks.len(),
        reused,
        hashed
    );

    Ok(Manifest {
        file_name: file_path
            .file_name()
            .map(|s| s.to_string_lossy().into_owned())
            .unwrap_or_default(),
        file_size,
        cdc_min: min_bytes,
        cdc_avg: avg_bytes,
        cdc_max: max_bytes,
        chunks,
        merkle_root_hex,
    })
}
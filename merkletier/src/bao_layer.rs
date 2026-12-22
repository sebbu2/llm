use anyhow::Result;
use bao::encode::outboard;
use std::fs;
use std::path::Path;

pub fn encode_outboard_chunk(data: &[u8], out_path: &Path) -> Result<(String, u64)> {
    let (outboard_bytes, root_hash) = outboard(data);
    fs::write(out_path, &outboard_bytes)?;
    let root_hex = hex_32(root_hash.as_bytes());
    Ok((root_hex, outboard_bytes.len() as u64))
}

pub fn compute_layer2_root(chunks: &[crate::manifest::ChunkEntry]) -> String {
    let mut hasher = blake3::Hasher::new();
    for c in chunks {
        hasher.update(c.bao_root_hex.as_bytes());
        hasher.update(&c.length.to_le_bytes());
    }
    hasher.finalize().to_hex().to_string()
}

fn hex_32(bytes: &[u8; 32]) -> String {
    bytes.iter().map(|b| format!("{b:02x}")).collect()
}
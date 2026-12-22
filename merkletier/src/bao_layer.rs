use anyhow::{bail, Result};
use bao::encode::outboard;
use std::fs;
use std::path::Path;

pub fn encode_outboard_chunk(data: &[u8], out_path: &Path) -> Result<(String, u64)> {
    let (outboard_bytes, root_hash) = outboard(data);
    fs::write(out_path, &outboard_bytes)?;
    let root_hex = hex_32(root_hash.as_bytes());
    Ok((root_hex, outboard_bytes.len() as u64))
}

pub fn verify_chunk_bao_and_blake3(
    data: &[u8],
    expected_blake3_hex: &str,
    expected_bao_root_hex: &str,
    outboard_path: Option<&Path>,
) -> Result<()> {
    let actual_hash = blake3::hash(data).to_hex().to_string();
    if actual_hash != expected_blake3_hex {
        bail!(
            "BLAKE3 mismatch: expected {expected_blake3_hex}, got {actual_hash}"
        );
    }

    let (computed_outboard, computed_root) = outboard(data);
    let computed_root_hex = hex_32(computed_root.as_bytes());
    if computed_root_hex != expected_bao_root_hex {
        bail!(
            "Bao root mismatch: expected {expected_bao_root_hex}, got {computed_root_hex}"
        );
    }

    if let Some(ob_path) = outboard_path {
        if ob_path.exists() {
            let stored_ob = fs::read(ob_path)?;
            if stored_ob != computed_outboard {
                bail!(
                    "Bao outboard bytes mismatch for {}",
                    ob_path.display()
                );
            }
        }
    }

    Ok(())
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
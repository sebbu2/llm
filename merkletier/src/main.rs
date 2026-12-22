mod bao_layer;
mod bundle;
mod config;
mod manifest;
mod transfer;

use anyhow::Result;
use clap::Parser;
use config::{Commands, EffectiveConfig};
use std::fs;
use std::path::PathBuf;

#[tokio::main]
async fn main() -> Result<()> {
    let cli = config::Cli::parse();
    let cfg = EffectiveConfig::from_cli(&cli)?;

    match cli.command {
        Commands::Manifest { file, out } => {
            let m = manifest::build_manifest_incremental(
                &file,
                cfg.min_bytes,
                cfg.avg_bytes,
                cfg.max_bytes,
                &cfg.state_dir,
                None,
            )?;
            let out_path = out.unwrap_or_else(|| cfg.state_dir.join("manifest.json"));
            fs::write(&out_path, serde_json::to_string_pretty(&m)?)?;
            println!("root={}", m.merkle_root_hex);
        }
        Commands::Bundle {
            file,
            manifest: manifest_path,
            out_dir,
            max_bundles,
            prev_manifest,
        } => {
            let m: manifest::Manifest = serde_json::from_str(&fs::read_to_string(manifest_path)?)?;
            let prev: Option<manifest::Manifest> = prev_manifest
                .map(|p| -> Result<_> { Ok(serde_json::from_str(&fs::read_to_string(p)?)?) })
                .transpose()?;
            let dir = out_dir.unwrap_or(cfg.bundle_dir);
            let paths = bundle::pack_bundles(&file, &m, prev.as_ref(), &dir, max_bundles)?;
            println!("packed {} bundle(s)", paths.len());
        }
        Commands::Fetch {
            manifest: manifest_path,
            base_url,
            out_file,
            bundle_urls: _,
        } => {
            let m: manifest::Manifest = serde_json::from_str(&fs::read_to_string(manifest_path)?)?;
            transfer::download_manifest_chunks(&cfg, &m, &base_url, &out_file).await?;
            println!("fetched to {}", out_file.display());
        }
        Commands::Sync {
            file,
            out_manifest,
            bundle_dir,
            max_bundles,
            prev_manifest,
        } => {
            let prev: Option<manifest::Manifest> = prev_manifest
                .map(|p| -> Result<_> { Ok(serde_json::from_str(&fs::read_to_string(p)?)?) })
                .transpose()?;
            let m = manifest::build_manifest_incremental(
                &file,
                cfg.min_bytes,
                cfg.avg_bytes,
                cfg.max_bytes,
                &cfg.state_dir,
                prev.as_ref(),
            )?;
            let out_path: PathBuf =
                out_manifest.unwrap_or_else(|| cfg.state_dir.join("manifest.json"));
            fs::write(&out_path, serde_json::to_string_pretty(&m)?)?;
            let dir = bundle_dir.unwrap_or(cfg.bundle_dir);
            let paths = bundle::pack_bundles(&file, &m, prev.as_ref(), &dir, max_bundles)?;
            println!("root={} bundles={}", m.merkle_root_hex, paths.len());
        }
    }

    Ok(())
}
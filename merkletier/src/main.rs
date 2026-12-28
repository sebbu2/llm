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
    Commands::Manifest {
            file,
            out,
            prev_manifest,
        } => {
            let prev: Option<manifest::Manifest> = match prev_manifest {
                Some(p) => Some(serde_json::from_str(&fs::read_to_string(p)?)?),
                None => {
                    let default_prev = cfg.state_dir.join("manifest.json");
                    if default_prev.exists() {
                        serde_json::from_str(&fs::read_to_string(default_prev)?).ok()
                    } else {
                        None
                    }
                }
            };
            let m = manifest::build_manifest_incremental(
                &file,
                cfg.min_bytes,
                cfg.avg_bytes,
                cfg.max_bytes,
                &cfg.state_dir,
                prev.as_ref(),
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
            base_file,
            base_manifest,
            bundle_urls,
        } => {
            let target: manifest::Manifest =
                serde_json::from_str(&fs::read_to_string(manifest_path)?)?;
            let prev: Option<manifest::Manifest> = base_manifest
                .map(|p| -> Result<_> { Ok(serde_json::from_str(&fs::read_to_string(p)?)?) })
                .transpose()?;
            let parsed_bundle_urls: Option<Vec<String>> = bundle_urls.map(|raw| {
                raw.split(',')
                    .map(|s| s.trim().to_string())
                    .filter(|s| !s.is_empty())
                    .collect()
            });
            transfer::update_to_target_version(
                &cfg,
                &target,
                base_file.as_deref(),
                prev.as_ref(),
                &base_url,
                parsed_bundle_urls.as_deref(),
                &out_file,
            )
            .await?;
            println!(
                "updated to {} (root={})",
                out_file.display(),
                target.merkle_root_hex
            );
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
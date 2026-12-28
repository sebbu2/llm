use anyhow::{Context, Result};
use clap::{Parser, Subcommand};
use ini::Ini;
use std::fs;
use std::path::{Component, Path, PathBuf};

#[cfg(all(feature = "tls", feature = "http2", feature = "http3"))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: tls, http2, http3)");

#[cfg(all(feature = "tls", feature = "http2", not(feature = "http3")))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: tls, http2)");

#[cfg(all(feature = "tls", not(feature = "http2"), feature = "http3"))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: tls, http3)");

#[cfg(all(feature = "tls", not(feature = "http2"), not(feature = "http3")))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: tls)");

#[cfg(all(not(feature = "tls"), feature = "http2", feature = "http3"))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: http2, http3)");

#[cfg(all(not(feature = "tls"), feature = "http2", not(feature = "http3")))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: http2)");

#[cfg(all(not(feature = "tls"), not(feature = "http2"), feature = "http3"))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: http3)");

#[cfg(all(not(feature = "tls"), not(feature = "http2"), not(feature = "http3")))]
const LONG_VERSION: &str = concat!(env!("CARGO_PKG_VERSION"), " (features: none)");

#[derive(Parser, Debug)]
#[command(
    name = "merkletier",
    about = "Two-layer FastCDC + Bao Merkle CLI",
    version = env!("CARGO_PKG_VERSION"),
    long_version = LONG_VERSION,
    disable_version_flag = true
)]
pub struct Cli {
    /// Print version and compiled features
    #[arg(short = 'V', long = "version", action = clap::ArgAction::Version)]
    pub version: Option<bool>,

    /// Path to .ini config (loaded before CLI overrides)
    #[arg(long, global = true)]
    pub config: Option<PathBuf>,

    #[arg(long, global = true)]
    pub state_dir: Option<PathBuf>,

    #[arg(long, global = true)]
    pub avg_bytes: Option<u32>,

    #[arg(long, global = true)]
    pub min_bytes: Option<u32>,

    #[arg(long, global = true)]
    pub max_bytes: Option<u32>,

    #[arg(long, global = true)]
    pub http_version: Option<String>,

    #[arg(long, global = true)]
    pub no_pipelining: Option<bool>,

    #[arg(long, global = true)]
    pub concurrency: Option<usize>,

    #[arg(long, global = true)]
    pub use_ranges: Option<bool>,

    #[arg(long, global = true)]
    pub ca_cert_path: Option<PathBuf>,

    #[arg(long, global = true)]
    pub insecure_skip_verify: Option<bool>,

    #[command(subcommand)]
    pub command: Commands,
}

#[derive(Subcommand, Debug)]
pub enum Commands {
    /// Step 1-3: Chunk, build/update manifest (reusing unchanged chunks), build/update Bao layer
    Manifest {
        #[arg(long)]
        file: PathBuf,
        #[arg(long)]
        out: Option<PathBuf>,
        /// Optional baseline manifest to diff/skip re-hashing against
        #[arg(long)]
        prev_manifest: Option<PathBuf>,
    },
    /// Step 4: Pack missing/changed chunks into N bundles
    Bundle {
        #[arg(long)]
        file: PathBuf,
        #[arg(long)]
        manifest: PathBuf,
        #[arg(long)]
        out_dir: Option<PathBuf>,
        #[arg(long, default_value_t = 4)]
        max_bundles: usize,
        /// Optional baseline manifest to diff against
        #[arg(long)]
        prev_manifest: Option<PathBuf>,
    },
    /// Step 5: Update directly from any older version (or fresh download) to target manifest
    Fetch {
        #[arg(long)]
        manifest: PathBuf,
        #[arg(long)]
        base_url: String,
        #[arg(long)]
        out_file: PathBuf,
        /// Existing local file from any earlier version (e.g., v1.bin)
        #[arg(long)]
        base_file: Option<PathBuf>,
        /// Manifest corresponding to --base-file (e.g., m1.json)
        #[arg(long)]
        base_manifest: Option<PathBuf>,
        /// Optional bundle URLs (comma-separated)
        #[arg(long)]
        bundle_urls: Option<String>,
    },
    /// Run manifest + bundle in one invocation
    Sync {
        #[arg(long)]
        file: PathBuf,
        #[arg(long)]
        out_manifest: Option<PathBuf>,
        #[arg(long)]
        bundle_dir: Option<PathBuf>,
        #[arg(long, default_value_t = 4)]
        max_bundles: usize,
        #[arg(long)]
        prev_manifest: Option<PathBuf>,
    },
}

#[derive(Debug, Clone)]
pub struct EffectiveConfig {
    pub min_bytes: u32,
    pub avg_bytes: u32,
    pub max_bytes: u32,
    pub state_dir: PathBuf,
    pub bundle_dir: PathBuf,
    pub max_bundles: usize,
    pub http_version: String,
    pub no_pipelining: bool,
    pub concurrency: usize,
    pub use_ranges: bool,
    pub ca_cert_path: Option<PathBuf>,
    pub insecure_skip_verify: bool,
}

fn clean_ini_value(raw: &str) -> &str {
    let without_comment = raw.split(['#', ';']).next().unwrap_or(raw);
    without_comment.trim().trim_matches('"').trim_matches('\'')
}

fn parse_ini_u32(section: &str, key: &str, raw: &str) -> Result<u32> {
    let val = clean_ini_value(raw);
    val.parse::<u32>()
        .with_context(|| format!("invalid [{section}].{key} value {val:?} (expected integer bytes)"))
}

fn parse_ini_usize(section: &str, key: &str, raw: &str) -> Result<usize> {
    let val = clean_ini_value(raw);
    val.parse::<usize>()
        .with_context(|| format!("invalid [{section}].{key} value {val:?} (expected integer)"))
}

fn parse_ini_bool(section: &str, key: &str, raw: &str) -> Result<bool> {
    let val = clean_ini_value(raw);
    val.parse::<bool>()
        .with_context(|| format!("invalid [{section}].{key} value {val:?} (expected true/false)"))
}

fn count_path_segments(path: &Path) -> usize {
    path.components()
        .filter(|c| matches!(c, Component::Normal(_)))
        .count()
}

fn ensure_dir_with_warning(label: &str, dir: &Path) -> Result<()> {
    if dir.exists() {
        return Ok(());
    }
    if count_path_segments(dir) > 1 {
        eprintln!(
            "warning: {label} '{}' does not exist and spans multiple folders; creating missing parent folders automatically. Confirm if you intended to create multiple folders.",
            dir.display()
        );
    } else {
        eprintln!("info: creating missing {label} '{}'", dir.display());
    }
    fs::create_dir_all(dir)
        .with_context(|| format!("failed to create {label} {}", dir.display()))?;
    Ok(())
}

impl EffectiveConfig {
    pub fn from_cli(cli: &Cli) -> Result<Self> {
        let mut cfg = Self {
            min_bytes: 512 * 1024,
            avg_bytes: 1024 * 1024,
            max_bytes: 4 * 1024 * 1024,
            state_dir: PathBuf::from("./.mt_state"),
            bundle_dir: PathBuf::from("./bundles"),
            max_bundles: 4,
            http_version: "auto".to_string(),
            no_pipelining: true,
            concurrency: 1,
            use_ranges: true,
            ca_cert_path: None,
            insecure_skip_verify: false,
        };

        // 1. Parse .ini first
        if let Some(ref path) = cli.config {
            let ini = Ini::load_from_file(path)
                .with_context(|| format!("failed to read ini file {}", path.display()))?;
            if let Some(sec) = ini.section(Some("chunking")) {
                if let Some(v) = sec.get("min_bytes") {
                    cfg.min_bytes = parse_ini_u32("chunking", "min_bytes", v)?;
                }
                if let Some(v) = sec.get("avg_bytes") {
                    cfg.avg_bytes = parse_ini_u32("chunking", "avg_bytes", v)?;
                }
                if let Some(v) = sec.get("max_bytes") {
                    cfg.max_bytes = parse_ini_u32("chunking", "max_bytes", v)?;
                }
            }
            if let Some(sec) = ini.section(Some("paths")) {
                if let Some(v) = sec.get("state_dir") {
                    let cleaned = clean_ini_value(v);
                    if !cleaned.is_empty() {
                        cfg.state_dir = PathBuf::from(cleaned);
                    }
                }
                if let Some(v) = sec.get("bundle_dir") {
                    let cleaned = clean_ini_value(v);
                    if !cleaned.is_empty() {
                        cfg.bundle_dir = PathBuf::from(cleaned);
                    }
                }
                if let Some(v) = sec.get("max_bundles") {
                    cfg.max_bundles = parse_ini_usize("paths", "max_bundles", v)?;
                }
            }
            if let Some(sec) = ini.section(Some("transfer")) {
                if let Some(v) = sec.get("http_version") {
                    let cleaned = clean_ini_value(v);
                    if !cleaned.is_empty() {
                        cfg.http_version = cleaned.to_string();
                    }
                }
                if let Some(v) = sec.get("no_pipelining") {
                    cfg.no_pipelining = parse_ini_bool("transfer", "no_pipelining", v)?;
                }
                if let Some(v) = sec.get("concurrency") {
                    cfg.concurrency = parse_ini_usize("transfer", "concurrency", v)?;
                }
                if let Some(v) = sec.get("use_ranges") {
                    cfg.use_ranges = parse_ini_bool("transfer", "use_ranges", v)?;
                }
                if let Some(v) = sec.get("ca_cert_path") {
                    let cleaned = clean_ini_value(v);
                    if !cleaned.is_empty() {
                        cfg.ca_cert_path = Some(PathBuf::from(cleaned));
                    }
                }
                if let Some(v) = sec.get("insecure_skip_verify") {
                    cfg.insecure_skip_verify =
                        parse_ini_bool("transfer", "insecure_skip_verify", v)?;
                }
            }
        }

        // 2. CLI overrides
        if let Some(v) = cli.state_dir.clone() {
            cfg.state_dir = v;
        }
        if let Some(v) = cli.avg_bytes {
            cfg.avg_bytes = v;
        }
        if let Some(v) = cli.min_bytes {
            cfg.min_bytes = v;
        }
        if let Some(v) = cli.max_bytes {
            cfg.max_bytes = v;
        }
        if let Some(v) = cli.http_version.clone() {
            cfg.http_version = v;
        }
        if let Some(v) = cli.no_pipelining {
            cfg.no_pipelining = v;
        }
        if let Some(v) = cli.concurrency {
            cfg.concurrency = v;
        }
        if let Some(v) = cli.use_ranges {
            cfg.use_ranges = v;
        }
        if let Some(v) = cli.ca_cert_path.clone() {
            cfg.ca_cert_path = Some(v);
        }
        if let Some(v) = cli.insecure_skip_verify {
            cfg.insecure_skip_verify = v;
        }

        ensure_dir_with_warning("state_dir", &cfg.state_dir)?;
        ensure_dir_with_warning("bundle_dir", &cfg.bundle_dir)?;

        Ok(cfg)
    }
}

use anyhow::{Context, Result};
use clap::{Parser, Subcommand};
use ini::Ini;
use std::path::PathBuf;

#[derive(Parser, Debug)]
#[command(name = "merkletier", about = "Two-layer FastCDC + Bao Merkle CLI")]
pub struct Cli {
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

impl EffectiveConfig {
    pub fn from_cli(cli: &Cli) -> Result<Self> {
        let mut cfg = Self {
            min_bytes: 512 * 1024,
            avg_bytes: 1024 * 1024, // 1 MiB default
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
                if let Some(v) = sec.get("min_bytes") { cfg.min_bytes = v.parse()?; }
                if let Some(v) = sec.get("avg_bytes") { cfg.avg_bytes = v.parse()?; }
                if let Some(v) = sec.get("max_bytes") { cfg.max_bytes = v.parse()?; }
            }
            if let Some(sec) = ini.section(Some("paths")) {
                if let Some(v) = sec.get("state_dir") { cfg.state_dir = PathBuf::from(v); }
                if let Some(v) = sec.get("bundle_dir") { cfg.bundle_dir = PathBuf::from(v); }
                if let Some(v) = sec.get("max_bundles") { cfg.max_bundles = v.parse()?; }
            }
            if let Some(sec) = ini.section(Some("transfer")) {
                if let Some(v) = sec.get("http_version") { cfg.http_version = v.to_string(); }
                if let Some(v) = sec.get("no_pipelining") { cfg.no_pipelining = v.parse()?; }
                if let Some(v) = sec.get("concurrency") { cfg.concurrency = v.parse()?; }
                if let Some(v) = sec.get("use_ranges") { cfg.use_ranges = v.parse()?; }
                if let Some(v) = sec.get("ca_cert_path") {
                    if !v.is_empty() { cfg.ca_cert_path = Some(PathBuf::from(v)); }
                }
                if let Some(v) = sec.get("insecure_skip_verify") {
                    cfg.insecure_skip_verify = v.parse()?;
                }
            }
        }

        // 2. CLI overrides
        if let Some(v) = cli.state_dir.clone() { cfg.state_dir = v; }
        if let Some(v) = cli.avg_bytes { cfg.avg_bytes = v; }
        if let Some(v) = cli.min_bytes { cfg.min_bytes = v; }
        if let Some(v) = cli.max_bytes { cfg.max_bytes = v; }
        if let Some(v) = cli.http_version.clone() { cfg.http_version = v; }
        if let Some(v) = cli.no_pipelining { cfg.no_pipelining = v; }
        if let Some(v) = cli.concurrency { cfg.concurrency = v; }
        if let Some(v) = cli.use_ranges { cfg.use_ranges = v; }
        if let Some(v) = cli.ca_cert_path.clone() { cfg.ca_cert_path = Some(v); }
        if let Some(v) = cli.insecure_skip_verify { cfg.insecure_skip_verify = v; }

        Ok(cfg)
    }
}
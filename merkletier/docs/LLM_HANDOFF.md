# LLM Handoff & Continuation Guide

## Constraints & Preferences (Do Not Violate)

1. **Always send full modified files** when changing code—never send partial patches or diff instructions.
2. **Use existing crates** (`fastcdc`, `bao`, `blake3`, `reqwest`, `h3`, `h3-quinn`, `quinn`, `rust-ini`, `clap`); do not hand-roll crypto or CDC algorithms.
3. **Feature gates:**
   - `default = ["http2", "tls"]`
   - `http2` must remain optional so `--no-default-features` works for HTTP/0.9, 1.0, and 1.1 only.
   - `tls` must remain facultative for default/`http2`/no-default-features and required for `http3`.
4. **Configuration precedence:** `.ini` is always parsed first, then CLI arguments override it.
5. **Direct multi-version updates:** Always keep manifests as full snapshots so clients can jump across arbitrary versions (e.g., `v1` → `v5`) without intermediate patching.

## Known Gaps / Good Next Tasks

- **Incoming chunk verification:** `update_to_target_version` writes downloaded range bodies directly to disk without yet verifying each chunk's BLAKE3 hash or Bao outboard slice.
- **Bundle fetching:** `--bundle-urls` is accepted in `src/config.rs` (`Commands::Fetch`) and currently ignored (`bundle_urls: _`) in `src/main.rs`. Wiring it to download `.mbundle` ranges via `bundle_index.json` is a natural next step.
- **Skipping BLAKE3 re-hash on unchanged files:** Currently `build_manifest_incremental` hashes each chunk with `blake3::hash(&buf)` to look up its `.bao` outboard (avoiding re-encoding the Bao tree). If a user wants to skip even the BLAKE3 hash when bytes at `(offset, length)` are identical, compare against a cached copy or fast checksum carefully.
- **HTTP/3 connection reuse:** `fetch_range_http3` currently opens a new QUIC endpoint/connection per coalesced range request. Reusing a single `quinn::Connection` / `h3::client::SendRequest` across ranges will improve performance.
- **Dependency notes:**
  - `reqwest` 0.12 does **not** have a working `http3` feature flag; HTTP/3 uses `h3` + `h3-quinn` + `quinn` directly.
  - `cargo::unused_dependencies` may warn on `rustls-pemfile`, `rustls-native-certs`, and `webpki-roots` during non-`http3` builds because they are only referenced inside `#[cfg(feature = "http3")]`.
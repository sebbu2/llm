# Architecture

`merkletier` uses a **Two-Layer Merkle Tree** design to separate content-defined chunking (for efficient delta reuse across shifted offsets) from cryptographic verification (using BLAKE3 and Bao outboard trees).

## Data Flow

```text
Input File
  │
  ▼  Layer 1: fastcdc::v2020::StreamCDC (min/avg/max bytes, default 1 MiB avg)
Chunks (offset, length)
  │
  ▼  BLAKE3 hash per chunk
hash_hex ──► Lookup in .mt_state/chunk_index.json & .mt_state/outboard/<hash>.bao
  │               ├── hit  ──► Reuse existing bao_root_hex & outboard_len
  │               └── miss ──► Layer 2: bao::encode::outboard() -> save .bao file
  ▼
Manifest (full snapshot JSON)
  ├── merkle_root_hex = BLAKE3(for each chunk: bao_root_hex || length_le)
  ├── Bundle step: diff against prev_manifest -> pack into N .mbundle files
  └── Fetch step: copy matching local hashes from base_file -> coalesce missing ranges -> HTTP/1.1 | HTTP/2 | HTTP/3
```

## Module Responsibilities

| Module | Purpose |
| :--- | :--- |
| `src/main.rs` | CLI entrypoint (`tokio::main`), dispatches `manifest`, `bundle`, `fetch`, and `sync` subcommands. |
| `src/config.rs` | `clap` CLI definitions + `rust-ini` loader. `.ini` is parsed first, then explicit CLI flags override it. |
| `src/manifest.rs` | Runs `fastcdc::v2020::StreamCDC`, maintains `chunk_index.json`, reuses existing Bao outboards by content hash, and provides `index_local_chunks_from_manifest` / `diff_missing_chunks` for multi-version jumps. |
| `src/bao_layer.rs` | Encodes per-chunk Bao outboard files (`bao::encode::outboard`) and computes the Layer-2 manifest root hash. |
| `src/bundle.rs` | Packs delta chunks into `max_bundles` length-prefixed `.mbundle` files (`MTBNDL01` magic header) plus `bundle_index.json`. |
| `src/transfer.rs` | Builds `reqwest::Client` (HTTP/0.9–1.1 / HTTP/2 / optional TLS) and `h3`/`h3-quinn`/`quinn` client (optional `http3` feature). Performs local chunk reuse, range coalescing, and HTTP `Range` downloads with `200 OK` fallback. |

## Multi-Version Direct Update Model

- Manifests are **full snapshots**, never chained diffs.
- `update_to_target_version` builds a `HashMap<hash_hex, (old_offset, length)>` from `base_manifest`.
- For every chunk in `target_manifest`:
  - If its `hash_hex` and `length` exist anywhere in `base_manifest`, it is copied locally from `base_file` (at `old_offset`) to `out_file` (at `new_offset`).
  - Otherwise, it is added to the missing list.
- Missing target chunks are sorted and coalesced (`coalesce_ranges`) into contiguous `[start, end)` byte ranges to minimize HTTP round-trips.

## Cargo Feature Matrix

| Feature | Enabled by default | Dependencies activated | Behavior |
| :--- | :---: | :--- | :--- |
| `http2` | Yes | `reqwest/http2` | Enables HTTP/2 adaptive window and `Version::HTTP_2`. |
| `tls` | Yes | `reqwest/rustls-tls` | Enables HTTPS and custom CA / `insecure_skip_verify` in `reqwest`. |
| `http3` | No | `tls`, `rustls`, `rustls-pemfile`, `rustls-native-certs`, `webpki-roots`, `h3`, `h3-quinn`, `quinn`, `http`, `futures` | Enables QUIC/HTTP/3 client path in `src/transfer.rs`. |
| *(none)* | — | — | Plain HTTP/0.9, HTTP/1.0, HTTP/1.1 only (`--no-default-features`). |

## On-Disk Formats

### `.mt_state/chunk_index.json`
Maps `hash_hex` -> `[length, bao_root_hex, outboard_len]`.

### `.mt_state/outboard/<hash_hex>.bao`
Raw Bao outboard bytes produced by `bao::encode::outboard`.

### `bundles/delta_XX.mbundle`
- 8-byte magic: `MTBNDL01`
- Repeated records: `u64` little-endian length followed by raw chunk bytes.

### `bundles/bundle_index.json`
Array of `{ hash_hex, bundle_file, bundle_offset, length }`.
# merkletier

A Rust CLI tool implementing a **Two-Layer Merkle Tree** using `fastcdc` (v2020) and `bao` (BLAKE3 outboard mode) for incremental hashing, delta bundling, and direct multi-version HTTP/HTTPS/QUIC updates.

## Features

- **Layer 1 (Content-Defined Chunking):** `fastcdc::v2020::StreamCDC` (defaulting to 1 MiB target chunks) + `blake3` hashes.
- **Layer 2 (Outboard Merkle Tree):** Per-chunk `bao` outboard encoding plus a manifest-level root hash, reusing existing chunk outboards across runs even when offsets shift.
- **Direct Multi-Version Updates:** Manifests are full snapshots, so clients can jump directly from `v1` to `v5` without patching intermediate versions.
- **Delta Bundling:** Packs only new/changed chunks into a small configurable number of `.mbundle` files (`bundle_index.json`).
- **Flexible Transport:** Supports HTTP/0.9, HTTP/1.0, HTTP/1.1, HTTP/2, optional TLS (`rustls`), and optional QUIC/HTTP/3 (`h3` + `h3-quinn` + `quinn`).
- **Range Coalescing:** Merges adjacent missing target byte ranges into single HTTP `Range` requests with automatic `200 OK` fallback.
- **Layered Configuration:** Loads `.ini` first, then allows any CLI flag to override it.

## Build Modes

```bash
# Default: HTTP/2 + TLS
cargo build

# HTTP/0.9, 1.0, 1.1 only (no HTTP/2, no TLS)
cargo build --no-default-features

# HTTP/0.9, 1.0, 1.1 only, WITH TLS
cargo build --no-default-features --features tls

# HTTP/2 + QUIC/HTTP/3 (automatically enables TLS)
cargo build --features http3
```

## Configuration (`.ini`)

```ini
[chunking]
min_bytes = 524288
avg_bytes = 1048576
max_bytes = 4194304

[paths]
state_dir = ./.mt_state
bundle_dir = ./bundles
max_bundles = 4

[transfer]
http_version = auto        # auto | http1 | http2 | http3
no_pipelining = true
concurrency = 1
use_ranges = true
ca_cert_path =
insecure_skip_verify = false
```

## Usage Examples

### 1. Build a manifest for a file (individual step)

```bash
merkletier --config config.example.ini --avg-bytes 1048576 \
  manifest --file data_v1.bin --out m1.json
```

### 2. Build an updated manifest (reusing existing Bao outboards)

```bash
merkletier --config config.example.ini \
  manifest --file data_v2.bin --out m2.json
```

### 3. Pack delta chunks into bundles

```bash
merkletier bundle \
  --file data_v2.bin \
  --manifest m2.json \
  --prev-manifest m1.json \
  --out-dir ./bundles \
  --max-bundles 4
```

### 4. Single-run manifest + bundle (`sync`)

```bash
merkletier --config config.example.ini \
  sync --file data_v2.bin \
  --prev-manifest m1.json \
  --out-manifest m2.json \
  --bundle-dir ./bundles \
  --max-bundles 4
```

### 5. Fresh download over HTTP/1.1 (no pipelining, Range requests)

```bash
merkletier --http-version http1 --no-pipelining true --concurrency 1 \
  fetch --manifest m2.json \
  --base-url https://example.com/data_v2.bin \
  --out-file restored.bin
```

### 6. Direct multi-version update (e.g., jumping from `v1` directly to `v5`)

```bash
merkletier fetch \
  --base-file v1.bin \
  --base-manifest m1.json \
  --manifest m5.json \
  --base-url https://cdn.example.com/releases/v5.bin \
  --out-file v5.bin
```

### 7. Download over QUIC / HTTP/3 with a custom CA certificate

```bash
# Requires: cargo build --features http3
merkletier --http-version http3 --ca-cert-path ./ca.pem \
  fetch --manifest m5.json \
  --base-url https://cdn.example.com/releases/v5.bin \
  --out-file v5.bin
```
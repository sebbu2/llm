# Individual steps (INI first, CLI overrides avg_bytes to 1 MiB)
cargo run -- --config config.example.ini --avg-bytes 1048576 manifest --file data_v1.bin --out m1.json
cargo run -- --config config.example.ini manifest --file data_v2.bin --out m2.json
cargo run -- bundle --file data_v2.bin --manifest m2.json --prev-manifest m1.json --max-bundles 4

# Range-based download over HTTP/1.1 without pipelining
cargo run -- --http-version http1 --no-pipelining true --concurrency 1 \
  fetch --manifest m2.json --base-url https://example.com/data_v2.bin --out-file restored.bin

# Single-run sync
cargo run -- --config config.example.ini sync --file data_v2.bin --prev-manifest m1.json
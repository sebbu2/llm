# App Inventory (`app_inventory.py`)

Collects, normalizes, and merges installed application metadata from **Android** (via `adb`, `stat`/`ls`, `dumpsys`, and `aapt2`) and **iOS** (via `ideviceinstaller` or `pymobiledevice3`, enriched with the Apple iTunes Lookup API) on Windows.

## Requirements

* **Python 3.10+** (standard library only).
* **Android (optional live collection):** `adb` (Android SDK Platform-Tools) with USB debugging enabled; `aapt2` on Windows (for `--pull-apks`) or an Android ARM64 `aapt2`/`aapt` binary on the device (for `--remote-aapt2`).
* **iOS (optional live collection):** `ideviceinstaller` or `pymobiledevice3`, plus network access for iTunes Lookup API enrichment.

## Features

* **Automatic UTF-8 output:** Configures Python `stdout`/`stderr` to UTF-8 and sets the Windows console output/input code page to `65001` (`SetConsoleOutputCP` / `SetConsoleCP`) automatically.
* **Name & ID cache (`app_names.json`):** Stores `platform`, `original_name`, `localized_name`, `app_id`, and `app_identifier` in a separate file so subsequent runs skip already-known apps unless `--force-names` is passed.
* **Chunked device queries:** Batches `stat` / `ls` size queries, `dumpsys package` version lookups, and remote `aapt2 dump badging` calls into chunks rather than spawning per-package commands.
* **Split-APK awareness:** Sums file sizes across `base.apk` and all `split_*.apk` files, and merges localized labels from matching `split_config.<locale>.apk` files.
* **Verbose & version flags:** Supports `-V` / `--version` and `-v` / `--verbose` (`-v` prints commands sent; `-vv` also prints received outputs).

## Usage

### Check Version & Verbose Output

```powershell
python .\app_inventory.py --version
python .\app_inventory.py --run-android --remote-aapt2 /data/local/tmp/aapt2 -v
python .\app_inventory.py --run-android --remote-aapt2 /data/local/tmp/aapt2 -vv
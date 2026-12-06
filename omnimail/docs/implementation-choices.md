# Implementation Choices

## 1. Dual-Mode Execution: External Libraries by Default, `--bundled-impl` Opt-In
* **Choice:** Use external libraries (`IMAPClient`, `jmap-engine`, `pythonbird`, `msal`, `keyring`, `cryptography`, `python-gnupg`) when available, while maintaining self-contained implementations in `protocols.py`, `auth.py`, `crypto.py`, `thunderbird.py`, and `sieve_proxy.py` under `--bundled-impl`.
* **Rationale:** External libraries reduce boilerplate for mature protocols and formats, while `--bundled-impl` gives deterministic control when a third-party library has incomplete protocol coverage, version drift, or PyInstaller packaging quirks.

## 2. Explicit Transport Security Modes (`plaintext`, `tls`, `starttls`)
* **Choice:** Expose `--security` (`--tls-mode`) with explicit choices `plaintext`, `tls`, and `starttls`, paired with a protocol-and-mode port table (`DEFAULT_PORTS`).
* **Rationale:** Implicit TLS (e.g., `993`, `995`, `465`), explicit upgrade (`STARTTLS` / `STLS` on `587`, `143`, `110`), and unencrypted local/test links (`plaintext`) behave differently at socket connect time. Making the mode explicit avoids silent port/TLS mismatches.

## 3. Lazy / On-Demand Prompting
* **Choice:** Allow CLI flags and REPL commands to omit connection details and prompt interactively only for missing fields.
* **Rationale:** Supports both scripted/automated CLI invocations and interactive exploration without forcing repetitive flags.

## 4. Local `.sieve` Rule Store + Translation Executor
* **Choice:** Store Sieve scripts under `~/.omnimail/sieve_scripts` with an `.active` marker and translate rules via `SieveTranslatorExecutor`.
* **Rationale:** Not every POP3, IMAP4, or JMAP server exposes a remote ManageSieve daemon; local rule storage plus a local RFC 5804 ManageSieve listener lets standard Sieve clients (or the REPL) manage rules and apply actions (`fileinto`, `redirect`, `addflag`, `removeflag`, `discard`, `keep`) directly against the mail backend.

## 5. Single-File PyInstaller Spec (`omnimail.spec`)
* **Choice:** Use `collect_all(...)` in `omnimail.spec` for packages with data files, CA bundles, or native/dynamic modules (`certifi`, `cryptography`, `msal`, `gnupg`, `keyring`, `prompt_toolkit`, `imapclient`, `jmap_engine`, `pythonbird`).
* **Rationale:** Single-executable builds frequently fail at runtime when CA certificates, OS keyring backends, or package metadata are omitted from the frozen bundle.

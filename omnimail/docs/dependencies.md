# Dependency Choices

| Package | Role | Notes & Packaging Impact |
| :--- | :--- | :--- |
| `click` | CLI option parsing, subcommands, interactive prompts (`prompt` / `confirm`) | Lightweight, predictable CLI ergonomics; works cleanly in frozen PyInstaller binaries. |
| `prompt-toolkit` | Interactive REPL loop and in-memory command history | Provides line editing and history for `omnimail repl`. |
| `httpx` | HTTP/2-capable client for JMAP session discovery/API calls and OAuth2 token exchange | Supports HTTP/2 (`http2=True`) used by JMAP endpoints. |
| `cryptography` | TLS/X.509 handling and S/MIME PKCS#7 signing/encryption | Widely used CFFI/Rust-backed crypto library; requires `collect_all("cryptography")` in PyInstaller. |
| `python-gnupg` | Wrapper around local `gpg` / `gpg2` binary and keyring | Delegates actual cryptographic operations to the system `gpg` agent/binary while exposing Python methods. |
| `msal` | Microsoft Identity Platform OAuth2 device code and push/number-matching flows | Handles polling and interactive user code/number-matching prompts. |
| `google-auth-oauthlib` | OAuth2 helpers for Google ecosystems | Included for OAuth2 workflows; needs `keyring.backends.Windows` or platform backend when frozen. |
| `keyring` | OS-native credential storage (Windows Credential Locker, macOS Keychain, SecretService) | Supports `encrypted` auth mode without storing plaintext passwords in config files. |
| `IMAPClient` | High-level IMAP4 wrapper used in default (non-`--bundled-impl`) mode | Wraps standard-library `imaplib` with friendlier folder/UID/flag methods. |
| `jmap-engine` | JMAP client library used in default mode | Targets JMAP mail operations alongside the bundled `JMAPClient`. |
| `pythonbird` | Thunderbird profile/address book helper in default mode | Paired with `ThunderbirdProfile` for `profiles.ini`, SQLite address books, and `msgFilterRules.dat`. |
| `pyinstaller` | Build-time tool to produce a standalone `.exe` / binary | Used during packaging (`pyinstaller --clean omnimail.spec`), not required at runtime. |

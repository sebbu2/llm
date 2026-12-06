# Architecture

OmniMail is structured as a layered CLI and interactive shell application separating **input/control**, **context & backend routing**, **protocol/crypto/local-mail engines**, and **background server execution**.

## High-Level Layers

1. **CLI & REPL Layer (`cli.py`, `repl.py`)**
   * Parses command flags (`--bundled-impl`, `--security`, protocol, host, port, auth options) using `click`.
   * Provides an interactive `prompt_toolkit` REPL (`OmniMailREPL`) with command history, live mode switching (`mode bundled|external`, `security plaintext|tls|starttls`), mailbox navigation, message reading/sending, Thunderbird rule execution, Sieve rule CRUD (`sieve list|show|create|modify|delete|activate|apply`), and ManageSieve server spawning.

2. **Context & Backend Dispatch Layer (`backends.py`)**
   * Holds mutable session state in `RuntimeContext`.
   * Prompts for missing connection, transport security, and authentication parameters via `prompt_connection_params`.
   * Applies transport security rules (`plaintext`, `tls`, `starttls`) via `apply_security_mode`.
   * Instantiates either third-party library clients (default) or self-contained `omnimail` clients (`--bundled-impl`).

3. **Authentication Layer (`auth.py`)**
   * Abstracts credential acquisition (`AuthManager`) across plain passwords, OS keyring secrets, OAuth2 Authorization Code (local HTTP loopback listener or manual console code entry), and OAuth2 Device Code / Push + Number Matching flows.
   * Formats SASL/HTTP tokens (`XOAUTH2`, `CRAM-MD5`).

4. **Protocol, Crypto, Thunderbird & Sieve Engines (`protocols.py`, `crypto.py`, `thunderbird.py`, `sieve_proxy.py`)**
   * `protocols.py`: `POP3Client`, `IMAP4Client`, `JMAPClient`, and `SMTPClient` with capability negotiation and TLS/STARTTLS/plaintext handling.
   * `crypto.py`: `CryptoEngine` for GnuPG keyring inspection/unlocking/encryption/decryption and X.509 S/MIME PKCS#7 signing/encryption.
   * `thunderbird.py`: `ThunderbirdProfile` for locating profiles, reading SQLite address books, parsing `msgFilterRules.dat`, and evaluating conditions against messages.
   * `sieve_proxy.py`: `SieveRuleManager` (`.sieve` rule storage and active state), `SieveTranslatorExecutor` (evaluating Sieve rules into backend mail actions), and `VirtualManageSieveServer` (RFC 5804 TCP server with foreground/background execution).


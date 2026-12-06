# OmniMail

A single-binary Python CLI and interactive REPL email client supporting **POP3**, **IMAP4**, **JMAP** (RFC 8620/8621), and **SMTP**, complete with:

* **Transport security modes:** `plaintext`, `tls` (implicit TLS), and `starttls` (`STLS` / `STARTTLS`).
* **Authentication methods:** plaintext passwords, OS-keyring-backed encrypted secrets, OAuth2 Authorization Code (local browser callback or manual console paste), and OAuth2 Device Flow / Push & Number Matching (`msal`).
* **Cryptography:** **GPG** (`python-gnupg`, local keyring discovery and passphrase/master-password unlocking) and **S/MIME** (`cryptography` PKCS#7 signing and encryption).
* **Thunderbird integration:** parses `profiles.ini`, `abook*.sqlite` / `history.sqlite` contacts, and `msgFilterRules.dat` conditions (including address book membership checks `is in ab` / `isn't in ab`) with optional recursive folder execution.
* **Sieve & Virtual ManageSieve Server:** interactive Sieve rule management (`list`, `show`, `create`, `modify`, `delete`, `activate`, `apply`) in the REPL plus a local **RFC 5804 ManageSieve** server (`foreground` or `background`) that translates Sieve scripts into upstream mail operations.
* **Dual backend mode:** delegates to existing third-party libraries by default, or uses the self-contained modules when `--bundled-impl` is passed.

---

## Project Layout

```text
omnimail/
├── README.md
├── pyproject.toml
├── omnimail.spec
├── docs/
│   ├── architecture.md
│   ├── implementation-choices.md
│   ├── dependencies.md
│   ├── apis.md
│   ├── internals.md
│   └── extending.md
└── src/
    └── omnimail/
        ├── __init__.py
        ├── auth.py
        ├── backends.py
        ├── cli.py
        ├── crypto.py
        ├── protocols.py
        ├── repl.py
        ├── sieve_proxy.py
        └── thunderbird.py

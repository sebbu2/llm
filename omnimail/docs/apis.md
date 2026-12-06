# APIs & Standards Used

## Mail & Sieve Protocols

* **POP3 (RFC 1939 / RFC 2595 `STLS` / RFC 2449 `CAPA`)**
  * Uses Python `poplib.POP3` / `poplib.POP3_SSL`, `capa()`, `stls()`, `uidl()`, `retr()`, `dele()`, `quit()`, and `AUTH XOAUTH2`.
* **IMAP4 (RFC 3501 / RFC 2595 `STARTTLS` / RFC 4551 `CONDSTORE` / RFC 6851 `MOVE`)**
  * Uses bundled `imaplib.IMAP4` / `IMAP4_SSL` (`capability`, `starttls`, `login`, `authenticate`, `list`, `select`, `uid`, `expunge`, `logout`) or `imapclient.IMAPClient` in default mode.
* **JMAP (RFC 8620 JMAP Core & RFC 8621 JMAP Mail)**
  * Fetches session metadata (`apiUrl`, `primaryAccounts`, `capabilities`) and issues JSON method call arrays (`Mailbox/get`, `Email/query`, `Email/get`, `Email/set`, `EmailSubmission/set`).
* **SMTP (RFC 5321 / RFC 3207 `STARTTLS` / RFC 4616 & XOAUTH2 SASL / RFC 6531 `SMTPUTF8`)**
  * Uses `smtplib.SMTP` / `smtplib.SMTP_SSL`, `ehlo()`, `starttls()`, `AUTH XOAUTH2`, and `send_message(..., mail_options=...)`.
* **ManageSieve (RFC 5804) & Sieve (RFC 5228)**
  * `VirtualManageSieveServer` implements TCP command handling (`CAPABILITY`, `AUTHENTICATE`, `LISTSCRIPTS`, `PUTSCRIPT`, `GETSCRIPT`, `SETACTIVE`, `DELETESCRIPT`, `HAVESPACE`, `NOOP`, `LOGOUT`).

## Authentication & Credential APIs

* **OAuth2 Authorization Code Flow:** Local ephemeral HTTP server on `127.0.0.1:8765/callback` (`http.server`) + `webbrowser.open(...)` or manual URL/code entry in console, followed by token exchange via `httpx.post`.
* **OAuth2 Device Flow / Push & Number Matching:** `msal.PublicClientApplication.initiate_device_flow` and `acquire_token_by_device_flow`.
* **OS Keyring:** `keyring.get_password` and `keyring.set_password`.

## Cryptography & Local Mail APIs

* **GnuPG:** `gnupg.GPG` (`list_keys`, `sign`, `encrypt`, `decrypt`) resolving `gpg` / `gpg2` and keyring directories (`~/.gnupg` or `%APPDATA%\gnupg`).
* **S/MIME (PKCS#7 / RFC 8551):** `cryptography.x509.load_pem_x509_certificate`, `serialization.load_pem_private_key`, `pkcs7.PKCS7SignatureBuilder`, and `pkcs7.PKCS7EnvelopeBuilder`.
* **Thunderbird Local Files:** `configparser.ConfigParser` for `profiles.ini`, read-only `sqlite3` queries (`file:...?mode=ro`) on `abook*.sqlite` / `history.sqlite`, and line/tuple parsing for `msgFilterRules.dat`.

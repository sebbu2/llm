# Internals

## 1. Connection & Security Resolution (`backends.py`)

`RuntimeContext` tracks configuration and live handles across a command or REPL session:

* `apply_security_mode(ctx)` maps `security_mode` to `use_ssl` and `starttls`:
  * `tls` -> `use_ssl=True`, `starttls=False`
  * `starttls` -> `use_ssl=False`, `starttls=True`
  * `plaintext` -> `use_ssl=False`, `starttls=False`
* If `ctx.port` is unset, it looks up `(ctx.protocol, ctx.security_mode)` in `DEFAULT_PORTS`.
* For `jmap`, if `ctx.host` has no `://` scheme, it prepends `http://` for `plaintext` or `https://` for `tls`/`starttls`.
* `prompt_connection_params(ctx)` checks required fields in order (`protocol`, `security_mode`, `host`, `port`, `username`, `auth_method`, and method-specific parameters) and prompts only for values that are `None` or empty.

## 2. Authentication Flow (`auth.py`)

`AuthManager.authenticate()` normalizes credentials into a dictionary:

* `{"type": "password", "secret": <str>}` for `plain` (direct/prompted password) and `encrypted` (fetched from or stored into `keyring`).
* `{"type": "xoauth2", "secret": <access_token>}` for `oauth2_browser`, `oauth2_device`, and `push_number`.
* `build_xoauth2_string` encodes `user=<u1>\x01auth=Bearer <token>\x01\x01` in Base64; `solve_cram_md5` computes an HMAC-MD5 digest response against a decoded challenge.

## 3. Thunderbird Rule & Contact Evaluation (`thunderbird.py`)

1. **Profile discovery:** Checks `%APPDATA%\Thunderbird\profiles.ini` on Windows, `~/Library/Thunderbird/profiles.ini` on macOS, or `~/.thunderbird/profiles.ini` on Linux for the default profile.
2. **Contact loading:** Scans `*.sqlite` files in the profile directory whose names start with `abook` or `history`, querying `PrimaryEmail` and `SecondEmail` values into per-file sets (`self.address_books`) and a combined set (`self.contacts`).
3. **Rule parsing:** Reads `msgFilterRules.dat`, grouping `name`, `enabled`, `type`, `condition` (`AND`/`OR` + `(field,op,value)` tuples), and `action` / `actionValue` pairs into `ThunderbirdRule` objects.
4. **Evaluation:** `evaluate_rule` inspects headers, `All Addresses`, or message body text (`msg.get_body`), applies string operators (`contains`, `doesn't contain`, `is`, `isn't`, `begins with`, `ends with`), and checks `is in ab` / `isn't in ab` using `email.utils.parseaddr`.

## 4. Sieve Storage, Execution & Background Server (`sieve_proxy.py`, `cli.py`)

* `SieveRuleManager` persists `.sieve` files in `~/.omnimail/sieve_scripts` and records the active script name in `.active`.
* `VirtualManageSieveServer` runs an `asyncio` TCP server on `listen_host:listen_port`. When `SETACTIVE` activates a script and `on_script_activated` is wired, `SieveTranslatorExecutor.execute_script_on_mailbox` scans messages in `INBOX` and maps matched actions (`fileinto`, `addflag`, `discard`, `redirect`) to backend operations.
* When `sieve-server --mode background` is invoked, `cli.py` re-spawns the process with `--mode foreground --is-child` using `DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP` on Windows or `start_new_session=True` on POSIX.

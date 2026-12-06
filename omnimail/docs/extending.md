# Extending OmniMail

## 1. Adding a New Authentication Mechanism

1. Add the new method name to `AuthConfig.method`, the `click.Choice` lists in `backends.py` and `cli.py`, and `prompt_connection_params` if extra prompts are needed.
2. Implement token or credential retrieval in `AuthManager.authenticate()` and return `{"type": "password" | "xoauth2", "secret": ...}` (or extend protocol clients to consume a new `type`).

## 2. Adding a New Mail Protocol or Extension

1. Implement a client class in `src/omnimail/protocols.py` (or wrap an external library in `src/omnimail/backends.py`).
2. Add default ports to `DEFAULT_PORTS` in `src/omnimail/backends.py` for `tls`, `starttls`, and `plaintext`.
3. Wire the protocol into `connect_backend()` (`backends.py`), `fetch_cmd` / `send_cmd` (`cli.py`), and `OmniMailREPL` (`repl.py`).

## 3. Adding Sieve Comparators, Tests, or Actions

1. Extend the rule regex and condition matcher in `SieveTranslatorExecutor.execute_script_on_mailbox` (`src/omnimail/sieve_proxy.py`) to support additional tests (such as `size`, `exists`, `allof`, `anyof`) or comparators (`is`, `contains`, `matches`, `regex`).
2. Add corresponding action branches (`fileinto`, `addflag`, `removeflag`, `discard`, `redirect`, `keep`, `reject`) and update `SieveRuleManager.build_sieve_script` if you want guided REPL creation for the new action.
3. Advertise the new Sieve capability string in `VirtualManageSieveServer._banner()`.

## 4. Adding Thunderbird Filter Conditions or Actions

1. Add operator handling in `ThunderbirdProfile.evaluate_rule` (`src/omnimail/thunderbird.py`) for any additional `msgFilterRules.dat` operators or headers.
2. Add corresponding action handling in `tb_apply_cmd` (`src/omnimail/cli.py`) and `_cmd_tb_apply` (`src/omnimail/repl.py`).

## 5. Updating PyInstaller Packaging for New Dependencies

Whenever you add a dependency that ships data files, CA certificates, plugins, or dynamic/native modules, add its package name to the `for pkg in (...)` loop in `omnimail.spec` and rebuild with `pyinstaller --clean omnimail.spec`.

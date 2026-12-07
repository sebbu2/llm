import shlex
import subprocess
import sys
from email.message import EmailMessage
import click
from prompt_toolkit import PromptSession
from prompt_toolkit.history import InMemoryHistory

from .backends import RuntimeContext, connect_backend, load_thunderbird
from .crypto import CryptoEngine
from .protocols import SMTPClient
from .sieve_proxy import SieveRuleManager, SieveTranslatorExecutor

KNOWN_EXTENSIONS: dict[str, list[str]] = {
    "imap4": [
        "CONDSTORE",
        "QRESYNC",
        "IDLE",
        "MOVE",
        "UIDPLUS",
        "ENABLE",
        "UTF8=ACCEPT",
        "LITERAL+",
        "NAMESPACE",
        "ID",
        "QUOTA",
        "ACL",
        "SORT",
        "THREAD",
        "SPECIAL-USE",
        "CREATE-SPECIAL-USE",
        "UNSELECT",
        "CHILDREN",
        "STARTTLS",
        "AUTH=XOAUTH2",
        "AUTH=PLAIN",
        "SASL-IR",
    ],
    "pop3": [
        "STLS",
        "TOP",
        "UIDL",
        "PIPELINING",
        "UTF8",
        "APOP",
        "USER",
        "RESP-CODES",
        "AUTH=XOAUTH2",
        "AUTH=CRAM-MD5",
        "AUTH=PLAIN",
    ],
    "smtp": [
        "STARTTLS",
        "SIZE",
        "8BITMIME",
        "SMTPUTF8",
        "DSN",
        "PIPELINING",
        "CHUNKING",
        "BINARYMIME",
        "AUTH=XOAUTH2",
        "AUTH=CRAM-MD5",
        "AUTH=PLAIN",
    ],
    "jmap": [
        "urn:ietf:params:jmap:core",
        "urn:ietf:params:jmap:mail",
        "urn:ietf:params:jmap:submission",
        "urn:ietf:params:jmap:vacationresponse",
        "urn:ietf:params:jmap:mdn",
        "urn:ietf:params:jmap:quota",
        "urn:ietf:params:jmap:sieve",
    ],
}

class OmniMailREPL:
    def __init__(self, ctx: RuntimeContext):
        self.ctx = ctx
        self.session = PromptSession(history=InMemoryHistory())
        self.selected_folder = "INBOX"
        self.sieve_mgr = SieveRuleManager()

    def run(self):
        impl_label = "bundled" if self.ctx.bundled_impl else "external-libs"
        click.secho(f"OmniMail REPL [{impl_label}] — type 'help' for commands, 'exit' to quit.", fg="green")

        while True:
            try:
                line = self.session.prompt(f"omnimail ({self.ctx.protocol or 'disconnected'}:{self.selected_folder})> ").strip()
            except (KeyboardInterrupt, EOFError):
                click.echo("\nExiting REPL.")
                break

            if not line:
                continue

            parts = shlex.split(line)
            cmd, args = parts[0].lower(), parts[1:]

            try:
                if cmd in ("exit", "quit"):
                    break
                elif cmd == "help":
                    self._print_help()
                elif cmd == "mode":
                    if args and args[0] in ("bundled", "external"):
                        self.ctx.bundled_impl = args[0] == "bundled"
                    click.echo(f"Implementation mode: {'bundled (--bundled-impl)' if self.ctx.bundled_impl else 'external libraries (default)'}")
                elif cmd == "security":
                    if args and args[0].lower() in ("plaintext", "tls", "starttls"):
                        self.ctx.security_mode = args[0].lower()
                        self.ctx.port = None
                        self.ctx.client = None
                    click.echo(f"Security mode: {self.ctx.security_mode or 'unselected (tls default)'}")
                elif cmd == "connect":
                    self.ctx.client = None
                    self.ctx.host = args[0] if len(args) > 0 else None
                    self.ctx.port = int(args[1]) if len(args) > 1 and args[1].isdigit() else None
                    if len(args) > 2 and args[2].lower() in ("plaintext", "tls", "starttls"):
                        self.ctx.security_mode = args[2].lower()
                    elif len(args) > 1 and not args[1].isdigit() and args[1].lower() in ("plaintext", "tls", "starttls"):
                        self.ctx.security_mode = args[1].lower()
                        self.ctx.port = None
                    connect_backend(self.ctx)
                    click.echo(f"Connected to {self.ctx.host}:{self.ctx.port} ({self.ctx.security_mode}) as {self.ctx.username}")
                elif cmd == "folders":
                    self._cmd_folders()
                elif cmd == "select" and args:
                    self.selected_folder = args[0]
                    if hasattr(self.ctx.client, "select_folder"):
                        self.ctx.client.select_folder(self.selected_folder)
                    elif hasattr(self.ctx.client, "conn") and hasattr(self.ctx.client.conn, "select"):
                        self.ctx.client.conn.select(self.selected_folder)
                elif cmd == "list":
                    self._cmd_list(args)
                elif cmd == "read" and args:
                    self._cmd_read(args[0], decrypt_gpg="--gpg" in args)
                elif cmd == "send":
                    self._cmd_send()
                elif cmd == "list":
                    self._cmd_list(args)
                elif cmd in ("test-extensions", "extensions"):
                    self._cmd_test_extensions()
                elif cmd == "tb-apply":
                    self._cmd_tb_apply(recursive="--recursive" in args)
                elif cmd == "sieve":
                    self._cmd_sieve(args)
                elif cmd == "sieve-server":
                    bg = "--background" in args
                    cmd_args = [
                        sys.executable,
                        *([a for a in sys.argv[1:] if a != "repl"]),
                        "sieve-server",
                        "--mode",
                        "background" if bg else "foreground",
                        "--backend-host",
                        self.ctx.host or click.prompt("Backend IMAP host"),
                        "--backend-port",
                        str(self.ctx.port or 993),
                        "-u",
                        self.ctx.username or click.prompt("Username"),
                    ]
                    subprocess.Popen(cmd_args) if bg else subprocess.run(cmd_args)
                else:
                    click.echo(f"Unknown command '{cmd}'. Type 'help'.")
            except Exception as exc:
                click.secho(f"Error: {exc}", fg="red")

    def _print_help(self):
        click.echo(
            "Commands:\n"
            "  connect [host] [port] [plaintext|tls|starttls]  Connect & authenticate\n"
            "  security [plaintext|tls|starttls]               Set/show transport security mode\n"
            "  mode [bundled|external]                         Toggle --bundled-impl vs external libs\n"
            "  folders                                         List mailboxes/folders\n"
            "  select <folder>                                 Set active folder (default: INBOX)\n"
            "  list [limit]                                    List messages in active folder\n"
            "  read <id|uid> [--gpg]                           Fetch and optionally GPG-decrypt message\n"
            "  send                                            Interactive SMTP send prompt\n"
            "  test-extensions                                 Test and list supported vs unsupported extensions"
            "  tb-apply [--recursive]                          Apply Thunderbird rules & address books\n"
            "  sieve list                                      List Sieve rules\n"
            "  sieve show <name>                               Display Sieve rule script\n"
            "  sieve create [name]                             Create a new Sieve rule\n"
            "  sieve modify <name>                             Modify an existing Sieve rule\n"
            "  sieve delete <name>                             Delete a Sieve rule\n"
            "  sieve activate <name>                           Mark a Sieve rule as active\n"
            "  sieve apply <name> [folder]                     Execute Sieve rule on folder\n"
            "  sieve-server [--background]                     Start virtual ManageSieve server\n"
            "  exit                                            Quit REPL"
        )

    def _read_multiline_sieve(self, initial_text: str = "") -> str:
        if initial_text:
            click.echo("Current script:\n" + initial_text)
        click.echo("Enter Sieve script lines (end with a single '.' line, or press Enter to keep existing):")
        lines: list[str] = []
        while True:
            row = self.session.prompt("sieve> ")
            if row.strip() == ".":
                break
            lines.append(row)
        if not lines and initial_text:
            return initial_text
        return "\r\n".join(lines) + ("\r\n" if lines else "")

    def _cmd_sieve(self, args: list[str]):
        sub = args[0].lower() if args else "list"
        sub_args = args[1:]

        if sub == "list":
            rules = self.sieve_mgr.list_rules()
            if not rules:
                click.echo(f"No Sieve rules found in {self.sieve_mgr.storage_dir}")
                return
            for r in rules:
                marker = " [ACTIVE]" if r.active else ""
                first_rule = next((ln.strip() for ln in r.content.splitlines() if ln.strip().startswith("if ")), "")
                click.echo(f"  - {r.name}{marker}: {first_rule}")

        elif sub == "show":
            if not sub_args:
                click.echo("Usage: sieve show <name>")
                return
            rec = self.sieve_mgr.get_rule(sub_args[0])
            click.echo(f"--- {rec.name} ({'ACTIVE' if rec.active else 'inactive'}) ---\n{rec.content}")

        elif sub == "create":
            name = sub_args[0] if sub_args else click.prompt("Rule name")
            mode = click.prompt(
                "Create mode",
                type=click.Choice(["guided", "raw"], case_sensitive=False),
                default="guided",
            )
            if mode == "guided":
                match_kind = click.prompt("Match type", type=click.Choice(["header", "address"], case_sensitive=False), default="header")
                field_or_header = click.prompt("Header / Address part", default="Subject" if match_kind == "header" else "From")
                comparator = click.prompt("Comparator", type=click.Choice(["contains", "is"], case_sensitive=False), default="contains")
                pattern = click.prompt("Match pattern")
                action_type = click.prompt(
                    "Action",
                    type=click.Choice(["fileinto", "redirect", "addflag", "removeflag", "discard", "keep"], case_sensitive=False),
                    default="fileinto",
                )
                action_target = None
                if action_type in ("fileinto", "redirect", "addflag", "removeflag"):
                    action_target = click.prompt("Action target (folder, email, or flag)")
                content = self.sieve_mgr.build_sieve_script(
                    match_kind, field_or_header, comparator, pattern, action_type, action_target
                )
            else:
                content = self._read_multiline_sieve()

            activate = click.confirm("Set as active rule?", default=True)
            rec = self.sieve_mgr.create_rule(name, content, activate=activate)
            click.echo(f"Saved Sieve rule '{rec.name}' ({'active' if rec.active else 'inactive'}).")

        elif sub in ("modify", "edit"):
            if not sub_args:
                click.echo("Usage: sieve modify <name>")
                return
            rec = self.sieve_mgr.get_rule(sub_args[0])
            rename_ans = click.prompt("New rule name (leave blank to keep)", default="", show_default=False).strip()
            new_name = rename_ans or None
            new_content = self._read_multiline_sieve(rec.content)
            activate = click.confirm("Set as active rule?", default=rec.active)
            updated = self.sieve_mgr.modify_rule(rec.name, new_content, new_name=new_name, activate=activate)
            click.echo(f"Updated Sieve rule '{updated.name}'.")

        elif sub in ("delete", "rm"):
            if not sub_args:
                click.echo("Usage: sieve delete <name>")
                return
            name = sub_args[0]
            if click.confirm(f"Delete Sieve rule '{name}'?", default=False):
                self.sieve_mgr.delete_rule(name)
                click.echo(f"Deleted Sieve rule '{name}'.")

        elif sub == "activate":
            if not sub_args:
                click.echo("Usage: sieve activate <name>")
                return
            rec = self.sieve_mgr.get_rule(sub_args[0])
            self.sieve_mgr.set_active(rec.name)
            click.echo(f"Active Sieve rule set to '{rec.name}'.")

        elif sub == "apply":
            rule_name = sub_args[0] if sub_args else self.sieve_mgr.get_active_name()
            if not rule_name:
                click.echo("Specify a rule name or activate a rule first.")
                return
            folder = sub_args[1] if len(sub_args) > 1 else self.selected_folder
            if not self.ctx.client:
                connect_backend(self.ctx)
            rec = self.sieve_mgr.get_rule(rule_name)
            executor = SieveTranslatorExecutor(
                self.ctx.client,
                smtp_client=SMTPClient(self.ctx.host, 587) if self.ctx.host else None,
                smtp_auth=self.ctx.auth_payload,
                username=self.ctx.username or "",
            )
            executor.execute_script_on_mailbox(rec.content, folder)
            click.echo(f"Applied rule '{rec.name}' to folder '{folder}'.")

        else:
            click.echo("Unknown sieve subcommand. Use: list, show, create, modify, delete, activate, apply")

    def _cmd_folders(self):
        if not self.ctx.client:
            connect_backend(self.ctx)
        c = self.ctx.client
        if hasattr(c, "list_folders") and not hasattr(c, "get_mailboxes"):
            res = c.list_folders()
            if res and isinstance(res[0], tuple):
                click.echo([item[-1] for item in res])
            else:
                click.echo(res)
        elif hasattr(c, "get_mailboxes"):
            click.echo([m.get("name") for m in c.get_mailboxes()])

    def _cmd_list(self, args: list[str]):
        """Lists messages, or with --count returns count (optionally --per-folder)."""
        if not self.ctx.client:
            connect_backend(self.ctx)

        count_only = False
        per_folder = False
        limit = 10

        for tok in args:
            low = tok.lower()
            if low in ("--count", "-c"):
                count_only = True
            elif low in ("--per-folder", "-p", "--all-folders"):
                per_folder = True
                count_only = True
            elif tok.isdigit():
                limit = int(tok)

        c = self.ctx.client

        if per_folder:
            counts: dict[str, int] = {}
            if hasattr(c, "folder_status") and hasattr(c, "list_folders") and not hasattr(c, "select_folder"):
                for f in c.list_folders():
                    st = c.folder_status(f, "(MESSAGES)")
                    counts[f] = int(st.get("MESSAGES", 0))
            elif hasattr(c, "folder_status") and hasattr(c, "list_folders") and hasattr(c, "select_folder"):
                for _, _, f in c.list_folders():
                    st = c.folder_status(f, ["MESSAGES"])
                    counts[f] = int(st.get(b"MESSAGES", st.get("MESSAGES", 0)))
            elif hasattr(c, "get_mailboxes"):
                for m in c.get_mailboxes():
                    counts[m.get("name", m.get("id", "unknown"))] = int(m.get("totalEmails", 0))
            elif hasattr(c, "stat_count"):
                cnt, _ = c.stat_count()
                counts["INBOX"] = cnt

            total = sum(counts.values())
            for folder_name, cnt in counts.items():
                click.echo(f"  {folder_name}: {cnt}")
            click.echo(f"Total across {len(counts)} folder(s): {total}")
            return

        if count_only:
            if hasattr(c, "folder_status") and not hasattr(c, "select_folder"):
                st = c.folder_status(self.selected_folder, "(MESSAGES HIGHESTMODSEQ)")
                cnt = int(st.get("MESSAGES", 0))
                modseq = st.get("HIGHESTMODSEQ")
                click.echo(f"{cnt}" + (f" (HIGHESTMODSEQ={modseq})" if modseq else ""))
            elif hasattr(c, "folder_status") and hasattr(c, "select_folder"):
                info = c.select_folder(self.selected_folder, readonly=True)
                exists = info.get(b"EXISTS")
                if exists is not None:
                    click.echo(int(exists))
                else:
                    st = c.folder_status(self.selected_folder, ["MESSAGES"])
                    click.echo(int(st.get("MESSAGES", st.get(b"MESSAGES", 0))))
            elif hasattr(c, "search_uids"):
                click.echo(len(c.search_uids(self.selected_folder, "ALL")))
            elif hasattr(c, "search") and hasattr(c, "select_folder"):
                c.select_folder(self.selected_folder, readonly=True)
                click.echo(len(c.search("ALL")))
            elif hasattr(c, "stat_count"):
                cnt, _ = c.stat_count()
                click.echo(cnt)
            elif hasattr(c, "query_and_get_emails"):
                click.echo(len(c.query_and_get_emails(limit=100000)))
            return

        if hasattr(c, "search_uids"):
            uids = c.search_uids(self.selected_folder, "ALL")[-limit:]
            click.echo(f"UIDs in {self.selected_folder}: {uids}")
        elif hasattr(c, "search") and hasattr(c, "select_folder"):
            c.select_folder(self.selected_folder)
            uids = c.search("ALL")[-limit:]
            click.echo(f"UIDs in {self.selected_folder}: {uids}")
        elif hasattr(c, "list_messages"):
            click.echo(c.list_messages()[:limit])
        elif hasattr(c, "query_and_get_emails"):
            for m in c.query_and_get_emails(limit=limit):
                click.echo(f"[{m.get('id')}] {m.get('subject')}")

    def _cmd_read(self, msg_id: str, decrypt_gpg: bool = False):
        if not self.ctx.client:
            connect_backend(self.ctx)
        c = self.ctx.client
        raw = b""
        if hasattr(c, "fetch_raw"):
            raw = c.fetch_raw(self.selected_folder, msg_id)
        elif hasattr(c, "uid_fetch"):
            fetched = c.uid_fetch([int(msg_id)], ["RFC822"])
            raw = fetched[int(msg_id)][b"RFC822"]
        elif hasattr(c, "fetch") and hasattr(c, "select_folder"):
            c.select_folder(self.selected_folder)
            fetched = c.fetch([int(msg_id)], ["RFC822"])
            raw = fetched[int(msg_id)][b"RFC822"]
        elif hasattr(c, "fetch_message"):
            raw = c.fetch_message(int(msg_id))

        text = raw.decode("utf-8", errors="replace")
        if decrypt_gpg:
            crypto = self.ctx.crypto or CryptoEngine()
            crypto.unlock_gpg_keyring()
            text = crypto.gpg_decrypt(text)
            self.ctx.crypto = crypto
        click.echo(text[:2000])

    def _cmd_send(self):
        smtp_host = click.prompt("SMTP host", default=self.ctx.host or "")
        smtp_port = click.prompt("SMTP port", type=int, default=587)
        recipient = click.prompt("To")
        subject = click.prompt("Subject")
        body = click.prompt("Body")

        msg = EmailMessage()
        msg["From"] = self.ctx.username or click.prompt("From")
        msg["To"] = recipient
        msg["Subject"] = subject
        msg.set_content(body)

        auth_payload = self.ctx.auth_payload
        if not auth_payload:
            temp_ctx = RuntimeContext(
                bundled_impl=self.ctx.bundled_impl,
                protocol="smtp",
                host=smtp_host,
                port=smtp_port,
                security_mode=self.ctx.security_mode or "starttls",
                username=msg["From"],
            )
            connect_backend(temp_ctx)
            auth_payload = temp_ctx.auth_payload

        SMTPClient(smtp_host, smtp_port).send(msg["From"], auth_payload, msg)
        click.echo("Sent.")

def _cmd_list(self, args: list[str]):
    """Lists messages, or with --count returns count (optionally --per-folder)."""
    if not self.ctx.client:
        connect_backend(self.ctx)

    count_only = False
    per_folder = False
    limit = 10
    positional: list[str] = []

    for tok in args:
        low = tok.lower()
        if low in ("--count", "-c"):
            count_only = True
        elif low in ("--per-folder", "-p", "--all-folders"):
            per_folder = True
            count_only = True
        elif tok.isdigit():
            limit = int(tok)
        else:
            positional.append(tok)

    c = self.ctx.client

    if per_folder:
        counts: dict[str, int] = {}
        # Bundled or imapclient IMAP4
        if hasattr(c, "folder_status") and hasattr(c, "list_folders"):
            for f in c.list_folders():
                st = c.folder_status(f, "(MESSAGES)")
                counts[f] = int(st.get("MESSAGES", 0))
        elif hasattr(c, "list_folders") and hasattr(c, "folder_status") is False and hasattr(c, "select_folder"):
            # imapclient.IMAPClient
            for _, _, f in c.list_folders():
                st = c.folder_status(f, ["MESSAGES"])
                counts[f] = int(st.get(b"MESSAGES", st.get("MESSAGES", 0)))
        elif hasattr(c, "get_mailboxes"):
            # JMAP
            for m in c.get_mailboxes():
                counts[m.get("name", m.get("id", "unknown"))] = int(m.get("totalEmails", 0))
        elif hasattr(c, "stat_count"):
            # POP3 has a single flat mailbox
            cnt, _ = c.stat_count()
            counts["INBOX"] = cnt

        total = sum(counts.values())
        for folder_name, cnt in counts.items():
            click.echo(f"  {folder_name}: {cnt}")
        click.echo(f"Total across {len(counts)} folder(s): {total}")
        return

    if count_only:
        if hasattr(c, "folder_status") and not hasattr(c, "select_folder"):
            st = c.folder_status(self.selected_folder, "(MESSAGES)")
            click.echo(int(st.get("MESSAGES", 0)))
        elif hasattr(c, "folder_status") and hasattr(c, "select_folder"):
            st = c.folder_status(self.selected_folder, ["MESSAGES"])
            click.echo(int(st.get(b"MESSAGES", st.get("MESSAGES", 0))))
        elif hasattr(c, "search_uids"):
            click.echo(len(c.search_uids(self.selected_folder, "ALL")))
        elif hasattr(c, "uid_search"):
            c.select_folder(self.selected_folder)
            click.echo(len(c.uid_search("ALL")))
        elif hasattr(c, "stat_count"):
            cnt, _ = c.stat_count()
            click.echo(cnt)
        elif hasattr(c, "query_and_get_emails"):
            click.echo(len(c.query_and_get_emails(limit=100000)))
        return

    if hasattr(c, "search_uids"):
        uids = c.search_uids(self.selected_folder, "ALL")[-limit:]
        click.echo(f"UIDs in {self.selected_folder}: {uids}")
    elif hasattr(c, "uid_search"):
        c.select_folder(self.selected_folder)
        uids = c.uid_search("ALL")[-limit:]
        click.echo(f"UIDs in {self.selected_folder}: {uids}")
    elif hasattr(c, "list_messages"):
        click.echo(c.list_messages()[:limit])
    elif hasattr(c, "query_and_get_emails"):
        for m in c.query_and_get_emails(limit=limit):
            click.echo(f"[{m.get('id')}] {m.get('subject')}")

def _cmd_test_extensions(self):
    """Tests and prints one line of supported extensions and one line of unsupported extensions."""
    if not self.ctx.client:
        connect_backend(self.ctx)

    proto = (self.ctx.protocol or "").lower()
    candidates = KNOWN_EXTENSIONS.get(proto, [])
    supported: list[str] = []
    unsupported: list[str] = []

    c = self.ctx.client

    if proto == "imap4":
        raw_caps: set[str] = set()
        if hasattr(c, "refresh_capabilities"):
            caps = c.refresh_capabilities() or []
            raw_caps = {str(x).upper() for x in caps}
            enabled = {str(x).upper() for x in getattr(c, "enabled_extensions", set())}
            raw_caps |= enabled
        elif hasattr(c, "capabilities"):
            # imapclient.IMAPClient exposes capabilities() as a method or tuple/set
            raw = c.capabilities() if callable(c.capabilities) else c.capabilities
            raw_caps = {
                (x.decode() if isinstance(x, bytes) else str(x)).upper()
                for x in (raw or [])
            }

        for ext in candidates:
            target = ext.upper()
            if target in raw_caps or any(cap.startswith(f"{target}=") for cap in raw_caps):
                supported.append(ext)
            else:
                unsupported.append(ext)

    elif proto == "pop3":
        caps_map: dict[str, list[str]] = {}
        if hasattr(c, "refresh_capabilities"):
            caps_map = c.refresh_capabilities() or {}
        elif hasattr(c, "conn") and hasattr(c.conn, "capa"):
            try:
                raw = c.conn.capa() or {}
                caps_map = {
                    (k.decode() if isinstance(k, bytes) else str(k)).upper(): []
                    for k in raw
                }
            except Exception:
                caps_map = {}

        auth_methods = {m.upper() for m in caps_map.get("AUTH", [])}
        for ext in candidates:
            target = ext.upper()
            if target.startswith("AUTH="):
                mech = target.split("=", 1)[1]
                (supported if mech in auth_methods else unsupported).append(ext)
            else:
                (supported if target in caps_map else unsupported).append(ext)

    elif proto == "smtp":
        features: dict[str, str] = {}
        if hasattr(c, "extensions") and c.extensions:
            features = {str(k).upper(): str(v).upper() for k, v in c.extensions.items()}
        elif hasattr(c, "esmtp_features") and c.esmtp_features:
            features = {str(k).upper(): str(v).upper() for k, v in c.esmtp_features.items()}

        auth_str = features.get("AUTH", "")
        for ext in candidates:
            target = ext.upper()
            if target.startswith("AUTH="):
                mech = target.split("=", 1)[1]
                (supported if mech in auth_str.split() else unsupported).append(ext)
            else:
                (supported if target in features else unsupported).append(ext)

    elif proto == "jmap":
        caps_dict: dict[str, Any] = {}
        if hasattr(c, "capabilities") and isinstance(c.capabilities, dict):
            caps_dict = c.capabilities
        elif hasattr(c, "session") and isinstance(c.session, dict):
            caps_dict = c.session.get("capabilities", {})

        present = {str(k).lower() for k in caps_dict.keys()}
        for ext in candidates:
            (supported if ext.lower() in present else unsupported).append(ext)

    else:
        click.echo("Supported extensions: none")
        click.echo("Not supported extensions: none")
        return

    click.echo(f"Supported extensions: {', '.join(supported) if supported else 'none'}")
    click.echo(f"Not supported extensions: {', '.join(unsupported) if unsupported else 'none'}")

    def _cmd_tb_apply(self, recursive: bool):
        if not self.ctx.client:
            connect_backend(self.ctx)
        tb = load_thunderbird(self.ctx)
        rules = tb.parse_filter_rules()
        click.echo(f"Loaded {len(rules)} rules and {len(tb.contacts)} contacts (recursive={recursive}).")

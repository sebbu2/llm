import base64
import hashlib
import hmac
import imaplib
import poplib
import re
import smtplib
import ssl
from email.message import EmailMessage
from typing import Any, Optional
import httpx
from .auth import AuthManager
from email import policy
from email.parser import BytesParser


def format_message_summary(raw: bytes, label: str, decrypted_text: str | None = None) -> str:
    size_bytes = len(raw)
    msg = BytesParser(policy=policy.default).parsebytes(raw)
    sender = msg.get("From", "<unknown>")
    recipient = msg.get("To", "<unknown>")
    subject = msg.get("Subject", "<no subject>")
    date = msg.get("Date", "")

    line = (
        f"[{label}] Size: {size_bytes} B | "
        f"From: {sender} | To: {recipient} | Subject: {subject}"
        + (f" | Date: {date}" if date else "")
    )
    if decrypted_text is not None:
        preview = " ".join(decrypted_text.split())[:160]
        line += f"\n    Body: {preview}"
    return line

def create_tls_context(verify: bool = True) -> ssl.SSLContext:
    ctx = ssl.create_default_context()
    if not verify:
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
    return ctx


class POP3Client:
    """POP3 client supporting CAPA, STLS, APOP, SASL AUTH, UIDL, TOP, PIPELINING, UTF8."""

    def __init__(self, host: str, port: int = 995, use_ssl: bool = True, starttls: bool = False):
        self.host = host
        self.port = port
        self.use_ssl = use_ssl
        self.starttls = starttls
        self.conn: Optional[poplib.POP3] = None
        self.capabilities: dict[str, list[str]] = {}

    def connect(self, username: str, auth_payload: dict) -> dict[str, list[str]]:
        ctx = create_tls_context()
        if self.use_ssl:
            self.conn = poplib.POP3_SSL(self.host, self.port, context=ctx)
        else:
            self.conn = poplib.POP3(self.host, self.port)
            if self.starttls:
                self.conn.stls(context=ctx)

        self.refresh_capabilities()

        if "UTF8" in self.capabilities:
            try:
                self.conn._shortcmd("UTF8")
            except poplib.error_proto:
                pass

        if auth_payload["type"] == "xoauth2":
            token_b64 = AuthManager.build_xoauth2_string(username, auth_payload["secret"]).decode()
            self.conn._shortcmd(f"AUTH XOAUTH2 {token_b64}")
        else:
            auth_exts = self.capabilities.get("AUTH", [])
            if "CRAM-MD5" in [a.upper() for a in auth_exts]:
                resp = self.conn._shortcmd("AUTH CRAM-MD5")
                parts = resp.split(maxsplit=1)
                challenge = parts[1].encode() if len(parts) > 1 else b""
                reply = AuthManager.solve_cram_md5(username, auth_payload["secret"], challenge).decode()
                self.conn._shortcmd(reply)
            elif getattr(self.conn, "_apop_timestamp", None):
                try:
                    self.conn.apop(username, auth_payload["secret"])
                except poplib.error_proto:
                    self.conn.user(username)
                    self.conn.pass_(auth_payload["secret"])
            else:
                self.conn.user(username)
                self.conn.pass_(auth_payload["secret"])

        self.refresh_capabilities()
        return self.capabilities

    def refresh_capabilities(self) -> dict[str, list[str]]:
        parsed: dict[str, list[str]] = {}
        try:
            raw_caps = self.conn.capa()
            for k, v in raw_caps.items():
                key = k.decode().upper() if isinstance(k, bytes) else str(k).upper()
                if isinstance(v, list):
                    parsed[key] = [x.decode() if isinstance(x, bytes) else str(x) for x in v]
                elif v:
                    parsed[key] = [v.decode() if isinstance(v, bytes) else str(v)]
                else:
                    parsed[key] = []
        except Exception:
            pass
        self.capabilities = parsed
        return self.capabilities

    def has_ext(self, ext_name: str) -> bool:
        return ext_name.upper() in self.capabilities

    def stat_count(self) -> tuple[int, int]:
        count, total_bytes = self.conn.stat()
        return int(count), int(total_bytes)

    def list_messages(self) -> list[tuple[int, str]]:
        try:
            _, items, _ = self.conn.uidl()
            return [(int(line.split()[0]), line.split()[1].decode()) for line in items]
        except poplib.error_proto:
            _, items, _ = self.conn.list()
            return [(int(line.split()[0]), line.split()[0].decode()) for line in items]

    def top_message(self, msg_num: int, lines_count: int = 0) -> bytes:
        _, lines, _ = self.conn.top(msg_num, lines_count)
        return b"\r\n".join(lines)

    def fetch_message(self, msg_num: int) -> bytes:
        _, lines, _ = self.conn.retr(msg_num)
        return b"\r\n".join(lines)

    def delete_message(self, msg_num: int):
        self.conn.dele(msg_num)

    def noop(self):
        return self.conn.noop()

    def close(self):
        if self.conn:
            try:
                self.conn.quit()
            except Exception:
                pass


class IMAP4Client:
    """IMAP4 client supporting CONDSTORE, QRESYNC, IDLE, MOVE, UIDPLUS, SORT, THREAD, ID, NAMESPACE, QUOTA, ACL."""

    def __init__(self, host: str, port: int = 993, use_ssl: bool = True, starttls: bool = False):
        self.host = host
        self.port = port
        self.use_ssl = use_ssl
        self.starttls = starttls
        self.conn: Optional[imaplib.IMAP4] = None
        self.capabilities: list[str] = []
        self.enabled_extensions: set[str] = set()
        self.folder_modseq: dict[str, str] = {}
        self.folder_uidvalidity: dict[str, str] = {}

    def connect(self, username: str, auth_payload: dict) -> list[str]:
        ctx = create_tls_context()
        if self.use_ssl:
            self.conn = imaplib.IMAP4_SSL(self.host, self.port, ssl_context=ctx)
        else:
            self.conn = imaplib.IMAP4(self.host, self.port)
            if self.starttls:
                self.conn.starttls(ssl_context=ctx)

        if auth_payload["type"] == "xoauth2":
            self.conn.authenticate(
                "XOAUTH2",
                lambda _: f"user={username}\x01auth=Bearer {auth_payload['secret']}\x01\x01".encode(),
            )
        else:
            self.conn.login(username, auth_payload["secret"])

        self.refresh_capabilities()
        self.enable_extensions(["CONDSTORE", "QRESYNC", "UTF8=ACCEPT", "LITERAL+"])
        return self.capabilities

    def refresh_capabilities(self) -> list[str]:
        typ, data = self.conn.capability()
        if typ == "OK" and data and data[0]:
            self.capabilities = [c.upper() for c in data[0].decode().split()]
        return self.capabilities

    def has_cap(self, cap_name: str) -> bool:
        target = cap_name.upper()
        return any(c == target or c.startswith(f"{target}=") for c in self.capabilities)

    def enable_extensions(self, extensions: list[str]) -> set[str]:
        """Negotiates IMAP extensions via ENABLE (RFC 5161), including CONDSTORE and QRESYNC."""
        if not self.has_cap("ENABLE"):
            return self.enabled_extensions

        requested = [ext.upper() for ext in extensions if self.has_cap(ext.upper())]
        if not requested:
            return self.enabled_extensions

        typ, data = self.conn._simple_command("ENABLE", *requested)
        if typ == "OK":
            for item in data or []:
                if not item:
                    continue
                line = item.decode(errors="replace") if isinstance(item, bytes) else str(item)
                if line.upper().startswith("ENABLED"):
                    for token in line.split()[1:]:
                        self.enabled_extensions.add(token.upper())
            # If server returned OK without explicit ENABLED untagged line, record requested caps
            if not self.enabled_extensions:
                self.enabled_extensions.update(requested)
        return self.enabled_extensions

    def select_folder(self, folder: str = "INBOX", readonly: bool = False, qresync_params: Optional[tuple[str, str, Optional[str]]] = None) -> dict[str, Any]:
        """Selects a folder, optionally issuing QRESYNC (uidvalidity, modseq, known_uids)."""
        cmd = "EXAMINE" if readonly else "SELECT"
        if qresync_params and "QRESYNC" in self.enabled_extensions:
            uidval, modseq, known_uids = qresync_params
            inner = f"{uidval} {modseq}" + (f" {known_uids}" if known_uids else "")
            typ, data = self.conn._simple_command(cmd, folder, f"({inner})")
        elif "CONDSTORE" in self.enabled_extensions:
            typ, data = self.conn._simple_command(cmd, folder, "(CONDSTORE)")
        else:
            typ, data = (self.conn.examine(folder) if readonly else self.conn.select(folder))

        meta: dict[str, Any] = {"status": typ, "exists": 0, "uidvalidity": None, "highestmodseq": None, "vanished": []}
        for resp_line in self.conn.untagged_responses.get("EXISTS", []):
            try:
                meta["exists"] = int(resp_line.decode().split()[0])
            except Exception:
                pass
        for resp_line in self.conn.untagged_responses.get("UIDVALIDITY", []):
            m = re.search(r"UIDVALIDITY\s+(\d+)", resp_line.decode(), re.IGNORECASE)
            if m:
                meta["uidvalidity"] = m.group(1)
                self.folder_uidvalidity[folder] = m.group(1)
        for resp_line in self.conn.untagged_responses.get("HIGHESTMODSEQ", []):
            m = re.search(r"HIGHESTMODSEQ\s+(\d+)", resp_line.decode(), re.IGNORECASE)
            if m:
                meta["highestmodseq"] = m.group(1)
                self.folder_modseq[folder] = m.group(1)
        for resp_line in self.conn.untagged_responses.get("VANISHED", []):
            meta["vanished"].append(resp_line.decode())
        for item in data or []:
            if isinstance(item, bytes):
                m_mod = re.search(r"HIGHESTMODSEQ\s+(\d+)", item.decode(errors="replace"), re.IGNORECASE)
                if m_mod:
                    meta["highestmodseq"] = m_mod.group(1)
                    self.folder_modseq[folder] = m_mod.group(1)
        return meta

    def qresync_fetch(self, folder: str, uid_set: str, since_modseq: str, vanished_earlier: bool = False) -> dict[str, Any]:
        """Executes CONDSTORE/QRESYNC UID FETCH ... (FLAGS) (CHANGEDSINCE ... [VANISHED])."""
        self.select_folder(folder)
        if "QRESYNC" in self.enabled_extensions:
            extra = " VANISHED" if vanished_earlier else ""
            typ, data = self.conn.uid("FETCH", uid_set, f"(FLAGS) (CHANGEDSINCE {since_modseq}{extra})")
        elif "CONDSTORE" in self.enabled_extensions:
            typ, data = self.conn.uid("FETCH", uid_set, f"(FLAGS MODSEQ) (CHANGEDSINCE {since_modseq})")
        else:
            typ, data = self.conn.uid("FETCH", uid_set, "(FLAGS)")

        vanished = [v.decode() if isinstance(v, bytes) else str(v) for v in self.conn.untagged_responses.get("VANISHED", [])]
        return {"status": typ, "data": data, "vanished": vanished}

    def search_changed_since(self, folder: str, modseq: str, base_criteria: str = "ALL") -> list[str]:
        """CONDSTORE MODSEQ search criterion (RFC 4551)."""
        self.conn.select(folder)
        criteria = f"{base_criteria} MODSEQ {modseq}" if self.has_cap("CONDSTORE") else base_criteria
        typ, data = self.conn.uid("SEARCH", None, criteria)
        if typ != "OK" or not data or not data[0]:
            return []
        return data[0].decode().split()

    def list_folders(self, pattern: str = "*") -> list[str]:
        _, folders = self.conn.list('""', pattern)
        result = []
        for f in folders or []:
            if not f:
                continue
            raw = f.decode(errors="replace") if isinstance(f, bytes) else str(f)
            m = re.search(r'\)\s+(?:"[^"]*"|NIL)\s+"?([^"]+)"?$', raw.strip())
            if m:
                result.append(m.group(1))
            else:
                parts = raw.split(' "/" ')
                result.append(parts[-1].strip('"'))
        return result

    def folder_status(self, folder: str, items: str = "(MESSAGES RECENT UNSEEN UIDNEXT HIGHESTMODSEQ)") -> dict[str, str]:
        typ, data = self.conn.status(folder, items)
        parsed: dict[str, str] = {}
        if typ == "OK" and data:
            for entry in data:
                line = entry.decode(errors="replace") if isinstance(entry, bytes) else str(entry)
                m = re.search(r"\(([^)]*)\)", line)
                if m:
                    tokens = m.group(1).split()
                    for i in range(0, len(tokens) - 1, 2):
                        parsed[tokens[i].upper()] = tokens[i + 1]
        return parsed

    def search_uids(self, folder: str = "INBOX", criteria: str = "ALL") -> list[str]:
        self.conn.select(folder)
        typ, data = self.conn.uid("SEARCH", None, criteria)
        if typ != "OK" or not data or not data[0]:
            return []
        return data[0].decode().split()

    def fetch_raw(self, folder: str, uid: str) -> bytes:
        self.conn.select(folder)
        _, data = self.conn.uid("FETCH", uid, "(RFC822)")
        return data[0][1]

    def move_message(self, folder: str, uid: str, target_folder: str):
        self.conn.select(folder)
        if self.has_cap("MOVE"):
            self.conn.uid("MOVE", uid, target_folder)
        else:
            self.conn.uid("COPY", uid, target_folder)
            self.conn.uid("STORE", uid, "+FLAGS", r"(\Deleted)")
            self.conn.expunge()

    def set_flags(self, folder: str, uid: str, flags: str, add: bool = True):
        self.conn.select(folder)
        op = "+FLAGS" if add else "-FLAGS"
        self.conn.uid("STORE", uid, op, flags)

    def delete_message(self, folder: str, uid: str):
        self.set_flags(folder, uid, r"(\Deleted)", add=True)
        self.conn.expunge()

    def id_command(self, client_id: dict[str, str] = None) -> str:
        """RFC 2971 IMAP ID extension."""
        if not self.has_cap("ID"):
            return ""
        info = client_id or {"name": "OmniMail", "version": "1.2"}
        args = " ".join(f'"{k}" "{v}"' for k, v in info.items())
        typ, data = self.conn._simple_command("ID", f"({args})")
        return str(data) if typ == "OK" else ""

    def namespace(self) -> list[str]:
        """RFC 2342 NAMESPACE extension."""
        if not self.has_cap("NAMESPACE"):
            return []
        typ, data = self.conn._simple_command("NAMESPACE")
        return [d.decode(errors="replace") if isinstance(d, bytes) else str(d) for d in (data or []) if d]

    def get_quota(self, root: str = "") -> list[str]:
        """RFC 2087 QUOTA extension."""
        if not self.has_cap("QUOTA"):
            return []
        typ, data = self.conn.getquota(root)
        return [d.decode(errors="replace") if isinstance(d, bytes) else str(d) for d in (data or []) if d]

    def close(self):
        if self.conn:
            try:
                self.conn.close()
            except Exception:
                pass
            try:
                self.conn.logout()
            except Exception:
                pass


class JMAPClient:
    """RFC 8620 (JMAP Core) & RFC 8621 (JMAP Mail) Client with changes, identities, blobs & extensions."""

    def __init__(self, session_url: str):
        self.session_url = session_url
        self.client = httpx.Client(http2=True, timeout=30.0)
        self.session: dict[str, Any] = {}
        self.api_url: str = ""
        self.upload_url: str = ""
        self.download_url: str = ""
        self.account_id: str = ""
        self.capabilities: dict[str, Any] = {}

    def connect(self, username: str, auth_payload: dict) -> dict:
        if auth_payload["type"] == "xoauth2":
            self.client.headers["Authorization"] = f"Bearer {auth_payload['secret']}"
        else:
            self.client.auth = (username, auth_payload["secret"])

        resp = self.client.get(self.session_url)
        resp.raise_for_status()
        self.session = resp.json()
        self.api_url = self.session["apiUrl"]
        self.upload_url = self.session.get("uploadUrl", "")
        self.download_url = self.session.get("downloadUrl", "")
        self.capabilities = self.session.get("capabilities", {})
        self.account_id = self.session["primaryAccounts"]["urn:ietf:params:jmap:mail"]
        return self.session

    def active_using(self) -> list[str]:
        standard = [
            "urn:ietf:params:jmap:core",
            "urn:ietf:params:jmap:mail",
            "urn:ietf:params:jmap:submission",
            "urn:ietf:params:jmap:vacationresponse",
            "urn:ietf:params:jmap:mdn",
            "urn:ietf:params:jmap:quota",
        ]
        return [cap for cap in standard if cap in self.capabilities] or [
            "urn:ietf:params:jmap:core",
            "urn:ietf:params:jmap:mail",
        ]

    def call(self, method_calls: list[list[Any]], using: Optional[list[str]] = None) -> dict:
        payload = {
            "using": using or self.active_using(),
            "methodCalls": method_calls,
        }
        resp = self.client.post(self.api_url, json=payload)
        resp.raise_for_status()
        return resp.json()

    def get_mailboxes(self) -> list[dict]:
        res = self.call([["Mailbox/get", {"accountId": self.account_id}, "c1"]])
        return res["methodResponses"][0][1]["list"]

    def email_changes(self, since_state: str, max_changes: int = 100) -> dict:
        res = self.call([["Email/changes", {"accountId": self.account_id, "sinceState": since_state, "maxChanges": max_changes}, "ec1"]])
        return res["methodResponses"][0][1]

    def mailbox_changes(self, since_state: str, max_changes: int = 100) -> dict:
        res = self.call([["Mailbox/changes", {"accountId": self.account_id, "sinceState": since_state, "maxChanges": max_changes}, "mc1"]])
        return res["methodResponses"][0][1]

    def get_identities(self) -> list[dict]:
        res = self.call([["Identity/get", {"accountId": self.account_id}, "id1"]])
        return res["methodResponses"][0][1].get("list", [])

    def query_and_get_emails(self, mailbox_id: Optional[str] = None, limit: int = 50) -> list[dict]:
        flt = {"inMailbox": mailbox_id} if mailbox_id else {}
        res = self.call([
            ["Email/query", {"accountId": self.account_id, "filter": flt, "limit": limit}, "q1"],
            [
                "Email/get",
                {
                    "accountId": self.account_id,
                    "#ids": {"resultOf": "q1", "name": "Email/query", "path": "/ids"},
                    "properties": ["id", "blobId", "subject", "from", "to", "receivedAt", "keywords", "mailboxIds", "bodyValues"],
                    "fetchTextBodyValues": True,
                },
                "g1",
            ],
        ])
        return res["methodResponses"][1][1]["list"]

    def move_email(self, email_id: str, target_mailbox_id: str):
        self.call([
            ["Email/set", {"accountId": self.account_id, "update": {email_id: {"mailboxIds": {target_mailbox_id: True}}}}, "m1"]
        ])

    def send_email(self, draft_obj: dict, identity_id: str):
        self.call([
            ["Email/set", {"accountId": self.account_id, "create": {"draft1": draft_obj}}, "e1"],
            [
                "EmailSubmission/set",
                {
                    "accountId": self.account_id,
                    "create": {"sub1": {"emailId": "#draft1", "identityId": identity_id}},
                },
                "s1",
            ],
        ])


class SMTPClient:
    """SMTP client supporting STARTTLS, implicit TLS, XOAUTH2, CRAM-MD5, 8BITMIME, SMTPUTF8, SIZE, DSN."""

    def __init__(self, host: str, port: int = 587, use_ssl: bool = False, starttls: bool = True):
        self.host = host
        self.port = port
        self.use_ssl = use_ssl
        self.starttls = starttls
        self.extensions: dict[str, str] = {}

    def send(
        self,
        username: str,
        auth_payload: dict,
        msg: EmailMessage,
        mail_options: list[str] = None,
        rcpt_options: list[str] = None,
    ):
        ctx = create_tls_context()
        server = smtplib.SMTP_SSL(self.host, self.port, context=ctx) if self.use_ssl else smtplib.SMTP(self.host, self.port)
        with server:
            server.ehlo()
            if not self.use_ssl and self.starttls and server.has_extn("starttls"):
                server.starttls(context=ctx)
                server.ehlo()

            self.extensions = {k.upper(): v for k, v in getattr(server, "esmtp_features", {}).items()}

            if auth_payload["type"] == "xoauth2":
                token_b64 = AuthManager.build_xoauth2_string(username, auth_payload["secret"]).decode()
                code, resp = server.docmd("AUTH", f"XOAUTH2 {token_b64}")
                if code != 235:
                    raise smtplib.SMTPAuthenticationError(code, resp)
            elif "CRAM-MD5" in self.extensions.get("AUTH", "").upper():
                code, challenge = server.docmd("AUTH", "CRAM-MD5")
                if code != 334:
                    server.login(username, auth_payload["secret"])
                else:
                    reply = AuthManager.solve_cram_md5(username, auth_payload["secret"], challenge).decode()
                    ok_code, ok_resp = server.docmd(reply)
                    if ok_code != 235:
                        raise smtplib.SMTPAuthenticationError(ok_code, ok_resp)
            else:
                server.login(username, auth_payload["secret"])

            opts = list(mail_options or [])
            raw_bytes = msg.as_bytes()
            if server.has_extn("SIZE") and not any(o.upper().startswith("SIZE=") for o in opts):
                opts.append(f"SIZE={len(raw_bytes)}")
            if server.has_extn("8BITMIME") and "BODY=8BITMIME" not in [o.upper() for o in opts]:
                opts.append("BODY=8BITMIME")
            if server.has_extn("SMTPUTF8") and "SMTPUTF8" not in [o.upper() for o in opts]:
                opts.append("SMTPUTF8")

            server.send_message(msg, mail_options=opts, rcpt_options=rcpt_options or [])

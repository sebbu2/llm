import imaplib
import poplib
import smtplib
import ssl
from email.message import EmailMessage
from typing import Any, Optional
import httpx
from .auth import AuthManager


def create_tls_context(verify: bool = True) -> ssl.SSLContext:
    ctx = ssl.create_default_context()
    if not verify:
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
    return ctx


class POP3Client:
    def __init__(self, host: str, port: int = 995, use_ssl: bool = True, starttls: bool = False):
        self.host = host
        self.port = port
        self.use_ssl = use_ssl
        self.starttls = starttls
        self.conn: Optional[poplib.POP3] = None

    def connect(self, username: str, auth_payload: dict) -> dict:
        ctx = create_tls_context()
        if self.use_ssl:
            self.conn = poplib.POP3_SSL(self.host, self.port, context=ctx)
        else:
            self.conn = poplib.POP3(self.host, self.port)
            if self.starttls:
                self.conn.stls(context=ctx)

        caps = {}
        try:
            caps = self.conn.capa()
        except poplib.error_proto:
            pass

        if auth_payload["type"] == "xoauth2":
            token_b64 = AuthManager.build_xoauth2_string(username, auth_payload["secret"]).decode()
            self.conn._shortcmd(f"AUTH XOAUTH2 {token_b64}")
        else:
            self.conn.user(username)
            self.conn.pass_(auth_payload["secret"])
        return caps

    def list_messages(self) -> list[tuple[int, str]]:
        _, items, _ = self.conn.uidl()
        return [(int(line.split()[0]), line.split()[1].decode()) for line in items]

    def fetch_message(self, msg_num: int) -> bytes:
        _, lines, _ = self.conn.retr(msg_num)
        return b"\r\n".join(lines)

    def delete_message(self, msg_num: int):
        self.conn.dele(msg_num)

    def close(self):
        if self.conn:
            self.conn.quit()


class IMAP4Client:
    def __init__(self, host: str, port: int = 993, use_ssl: bool = True, starttls: bool = False):
        self.host = host
        self.port = port
        self.use_ssl = use_ssl
        self.starttls = starttls
        self.conn: Optional[imaplib.IMAP4] = None
        self.capabilities: list[str] = []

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

        typ, data = self.conn.capability()
        if typ == "OK":
            self.capabilities = data[0].decode().split()
        if "ENABLE" in self.capabilities and "CONDSTORE" in self.capabilities:
            self.conn._simple_command("ENABLE", "CONDSTORE")
        return self.capabilities

    def list_folders(self) -> list[str]:
        _, folders = self.conn.list()
        result = []
        for f in folders:
            parts = f.decode().split(' "/" ')
            result.append(parts[-1].strip('"'))
        return result

    def search_uids(self, folder: str = "INBOX", criteria: str = "ALL") -> list[str]:
        self.conn.select(folder)
        _, data = self.conn.uid("SEARCH", None, criteria)
        return data[0].decode().split()

    def fetch_raw(self, folder: str, uid: str) -> bytes:
        self.conn.select(folder)
        _, data = self.conn.uid("FETCH", uid, "(RFC822)")
        return data[0][1]

    def move_message(self, folder: str, uid: str, target_folder: str):
        self.conn.select(folder)
        if "MOVE" in self.capabilities:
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

    def close(self):
        if self.conn:
            try:
                self.conn.close()
            except Exception:
                pass
            self.conn.logout()


class JMAPClient:
    """RFC 8620 (JMAP Core) & RFC 8621 (JMAP Mail) Client."""

    def __init__(self, session_url: str):
        self.session_url = session_url
        self.client = httpx.Client(http2=True, timeout=30.0)
        self.session: dict[str, Any] = {}
        self.api_url: str = ""
        self.account_id: str = ""

    def connect(self, username: str, auth_payload: dict) -> dict:
        if auth_payload["type"] == "xoauth2":
            self.client.headers["Authorization"] = f"Bearer {auth_payload['secret']}"
        else:
            self.client.auth = (username, auth_payload["secret"])

        resp = self.client.get(self.session_url)
        resp.raise_for_status()
        self.session = resp.json()
        self.api_url = self.session["apiUrl"]
        self.account_id = self.session["primaryAccounts"]["urn:ietf:params:jmap:mail"]
        return self.session

    def call(self, method_calls: list[list[Any]], using: Optional[list[str]] = None) -> dict:
        payload = {
            "using": using or [
                "urn:ietf:params:jmap:core",
                "urn:ietf:params:jmap:mail",
                "urn:ietf:params:jmap:submission",
            ],
            "methodCalls": method_calls,
        }
        resp = self.client.post(self.api_url, json=payload)
        resp.raise_for_status()
        return resp.json()

    def get_mailboxes(self) -> list[dict]:
        res = self.call([["Mailbox/get", {"accountId": self.account_id}, "c1"]])
        return res["methodResponses"][0][1]["list"]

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
    def __init__(self, host: str, port: int = 587, use_ssl: bool = False, starttls: bool = True):
        self.host = host
        self.port = port
        self.use_ssl = use_ssl
        self.starttls = starttls

    def send(self, username: str, auth_payload: dict, msg: EmailMessage, mail_options: list[str] = None):
        ctx = create_tls_context()
        server = smtplib.SMTP_SSL(self.host, self.port, context=ctx) if self.use_ssl else smtplib.SMTP(self.host, self.port)
        with server:
            server.ehlo()
            if not self.use_ssl and self.starttls and server.has_extn("starttls"):
                server.starttls(context=ctx)
                server.ehlo()

            if auth_payload["type"] == "xoauth2":
                token_b64 = AuthManager.build_xoauth2_string(username, auth_payload["secret"]).decode()
                code, resp = server.docmd("AUTH", f"XOAUTH2 {token_b64}")
                if code != 235:
                    raise smtplib.SMTPAuthenticationError(code, resp)
            else:
                server.login(username, auth_payload["secret"])

            opts = mail_options or []
            if server.has_extn("SMTPUTF8") and "SMTPUTF8" not in opts:
                opts.append("SMTPUTF8")
            server.send_message(msg, mail_options=opts)

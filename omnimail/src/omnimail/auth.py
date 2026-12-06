import base64
import hashlib
import hmac
import http.server
import socketserver
import threading
import urllib.parse
import webbrowser
from dataclasses import dataclass
from typing import Optional
import click
import httpx
import keyring
import msal


@dataclass
class AuthConfig:
    method: str  # plain, encrypted, oauth2_browser, oauth2_device, push_number
    username: str
    password: Optional[str] = None
    client_id: Optional[str] = None
    tenant_id: str = "common"
    auth_url: Optional[str] = None
    token_url: Optional[str] = None
    device_auth_url: Optional[str] = None
    scopes: list[str] = None
    interactive_mode: str = "console"  # "browser" or "console"


class AuthManager:
    def __init__(self, config: AuthConfig):
        self.cfg = config
        self.access_token: Optional[str] = None

    def get_secret(self) -> str:
        if self.cfg.method == "encrypted":
            secret = keyring.get_password("omnimail", self.cfg.username)
            if not secret:
                secret = click.prompt(f"Unlock encrypted credential for {self.cfg.username}", hide_input=True)
                keyring.set_password("omnimail", self.cfg.username, secret)
            return secret
        if self.cfg.password:
            return self.cfg.password
        return click.prompt(f"Password for {self.cfg.username}", hide_input=True)

    def authenticate(self) -> dict:
        """Returns auth payload: {'type': 'password'|'xoauth2', 'secret': str}."""
        if self.cfg.method in ("plain", "encrypted"):
            return {"type": "password", "secret": self.get_secret()}

        if self.cfg.method == "oauth2_browser":
            token = self._oauth2_browser_flow()
            return {"type": "xoauth2", "secret": token}

        if self.cfg.method in ("oauth2_device", "push_number"):
            token = self._device_or_number_matching_flow()
            return {"type": "xoauth2", "secret": token}

        raise ValueError(f"Unsupported auth method: {self.cfg.method}")

    def _oauth2_browser_flow(self) -> str:
        redirect_port = 8765
        redirect_uri = f"http://localhost:{redirect_port}/callback"
        auth_code_holder = {"code": None}

        class CallbackHandler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                parsed = urllib.parse.urlparse(self.path)
                qs = urllib.parse.parse_qs(parsed.query)
                auth_code_holder["code"] = qs.get("code", [None])[0]
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b"Authentication complete. You may close this window.")

            def log_message(self, *args):
                pass

        scopes = " ".join(self.cfg.scopes or ["openid", "email", "offline_access"])
        params = urllib.parse.urlencode({
            "client_id": self.cfg.client_id,
            "response_type": "code",
            "redirect_uri": redirect_uri,
            "scope": scopes,
            "login_hint": self.cfg.username,
        })
        full_url = f"{self.cfg.auth_url}?{params}"

        if self.cfg.interactive_mode == "browser":
            with socketserver.TCPServer(("127.0.0.1", redirect_port), CallbackHandler) as httpd:
                webbrowser.open(full_url)
                httpd.handle_request()
            code = auth_code_holder["code"]
        else:
            click.echo(f"\nOpen this URL in any browser:\n{full_url}\n")
            code = click.prompt("Paste the authorization code (or full redirect URL)")
            if "code=" in code:
                code = urllib.parse.parse_qs(urllib.parse.urlparse(code).query)["code"][0]

        resp = httpx.post(self.cfg.token_url, data={
            "client_id": self.cfg.client_id,
            "grant_type": "authorization_code",
            "code": code,
            "redirect_uri": redirect_uri,
        })
        resp.raise_for_status()
        self.access_token = resp.json()["access_token"]
        return self.access_token

    def _device_or_number_matching_flow(self) -> str:
        """Handles OAuth2 Device Code & Authenticator App Number Matching."""
        authority = f"https://login.microsoftonline.com/{self.cfg.tenant_id}"
        app = msal.PublicClientApplication(self.cfg.client_id, authority=authority)
        scopes = self.cfg.scopes or ["https://outlook.office365.com/IMAP.AccessAsUser.All",
                                    "https://outlook.office365.com/SMTP.Send"]

        flow = app.initiate_device_flow(scopes=scopes)
        if "user_code" not in flow:
            raise RuntimeError(f"Failed to initiate device/push flow: {flow}")

        click.secho(f"\n[Push / Number Matching] {flow['message']}", fg="cyan", bold=True)
        if self.cfg.interactive_mode == "browser" and "verification_uri" in flow:
            webbrowser.open(flow["verification_uri"])

        result = app.acquire_token_by_device_flow(flow)
        if "access_token" not in result:
            raise RuntimeError(f"Authentication failed: {result.get('error_description')}")
        self.access_token = result["access_token"]
        return self.access_token

    @staticmethod
    def build_xoauth2_string(username: str, token: str) -> bytes:
        auth_str = f"user={username}\x01auth=Bearer {token}\x01\x01"
        return base64.b64encode(auth_str.encode("utf-8"))

    @staticmethod
    def solve_cram_md5(username: str, password: str, challenge_b64: bytes) -> bytes:
        challenge = base64.b64decode(challenge_b64)
        digest = hmac.new(password.encode("utf-8"), challenge, hashlib.md5).hexdigest()
        return base64.b64encode(f"{username} {digest}".encode("utf-8"))

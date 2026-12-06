from dataclasses import dataclass
from typing import Any, Optional
import click

from .auth import AuthConfig, AuthManager
from .crypto import CryptoEngine
from .protocols import IMAP4Client, JMAPClient, POP3Client, SMTPClient
from .thunderbird import ThunderbirdProfile


DEFAULT_PORTS = {
    ("pop3", "tls"): 995,
    ("pop3", "starttls"): 110,
    ("pop3", "plaintext"): 110,
    ("imap4", "tls"): 993,
    ("imap4", "starttls"): 143,
    ("imap4", "plaintext"): 143,
    ("smtp", "tls"): 465,
    ("smtp", "starttls"): 587,
    ("smtp", "plaintext"): 25,
    ("jmap", "tls"): 443,
    ("jmap", "starttls"): 443,
    ("jmap", "plaintext"): 80,
}


@dataclass
class RuntimeContext:
    bundled_impl: bool = False
    protocol: Optional[str] = None
    host: Optional[str] = None
    port: Optional[int] = None
    security_mode: Optional[str] = None  # "plaintext", "tls", "starttls"
    username: Optional[str] = None
    auth_method: Optional[str] = None
    interactive_mode: Optional[str] = None
    password: Optional[str] = None
    client_id: Optional[str] = None
    tenant_id: str = "common"
    auth_url: Optional[str] = None
    token_url: Optional[str] = None
    starttls: bool = False
    use_ssl: bool = True
    auth_payload: Optional[dict] = None
    client: Any = None
    crypto: Optional[CryptoEngine] = None
    tb: Optional[ThunderbirdProfile] = None


def apply_security_mode(ctx: RuntimeContext) -> None:
    """Normalizes use_ssl, starttls, and default port from security_mode."""
    mode = (ctx.security_mode or "tls").lower()
    ctx.security_mode = mode
    if mode == "tls":
        ctx.use_ssl = True
        ctx.starttls = False
    elif mode == "starttls":
        ctx.use_ssl = False
        ctx.starttls = True
    elif mode == "plaintext":
        ctx.use_ssl = False
        ctx.starttls = False
    else:
        raise ValueError(f"Unsupported security mode: {mode}")

    if ctx.protocol and not ctx.port:
        ctx.port = DEFAULT_PORTS.get((ctx.protocol, mode), 993)

    if ctx.protocol == "jmap" and ctx.host and "://" not in ctx.host:
        scheme = "http" if mode == "plaintext" else "https"
        ctx.host = f"{scheme}://{ctx.host}"


def prompt_connection_params(ctx: RuntimeContext) -> RuntimeContext:
    """Interactively prompts for any missing connection, security, or auth parameters."""
    if not ctx.protocol:
        ctx.protocol = click.prompt(
            "Protocol",
            type=click.Choice(["pop3", "imap4", "jmap", "smtp"], case_sensitive=False),
            default="imap4",
        )

    if not ctx.security_mode:
        default_sec = "tls" if ctx.protocol in ("imap4", "pop3", "jmap") else "starttls"
        ctx.security_mode = click.prompt(
            "Connection security",
            type=click.Choice(["plaintext", "tls", "starttls"], case_sensitive=False),
            default=default_sec,
        )

    apply_security_mode(ctx)

    if not ctx.host:
        prompt_label = "JMAP session/well-known URL or host" if ctx.protocol == "jmap" else "Server host"
        ctx.host = click.prompt(prompt_label)
        apply_security_mode(ctx)

    if not ctx.port:
        fallback_port = DEFAULT_PORTS.get((ctx.protocol, ctx.security_mode), 993)
        ctx.port = click.prompt("Server port", type=int, default=fallback_port)

    if not ctx.username:
        ctx.username = click.prompt("Username / Email")

    if not ctx.auth_method:
        ctx.auth_method = click.prompt(
            "Authentication method",
            type=click.Choice(
                ["plain", "encrypted", "oauth2_browser", "oauth2_device", "push_number"],
                case_sensitive=False,
            ),
            default="plain",
        )

    if ctx.auth_method in ("oauth2_browser", "oauth2_device", "push_number"):
        if not ctx.interactive_mode:
            ctx.interactive_mode = click.prompt(
                "OAuth2 / Push prompt mode",
                type=click.Choice(["console", "browser"], case_sensitive=False),
                default="browser" if ctx.auth_method == "oauth2_browser" else "console",
            )
        if not ctx.client_id:
            ctx.client_id = click.prompt("OAuth2 Client ID")
        if ctx.auth_method == "oauth2_browser":
            if not ctx.auth_url:
                ctx.auth_url = click.prompt("OAuth2 Authorization URL")
            if not ctx.token_url:
                ctx.token_url = click.prompt("OAuth2 Token URL")
        elif ctx.auth_method in ("oauth2_device", "push_number") and not ctx.tenant_id:
            ctx.tenant_id = click.prompt("Tenant ID", default="common")
    elif ctx.auth_method == "plain" and not ctx.password:
        ctx.password = click.prompt("Password", hide_input=True)

    return ctx


def connect_backend(ctx: RuntimeContext) -> Any:
    """Authenticates and opens a client using external libraries (default) or bundled modules."""
    prompt_connection_params(ctx)
    apply_security_mode(ctx)

    auth_cfg = AuthConfig(
        method=ctx.auth_method,
        username=ctx.username,
        password=ctx.password,
        client_id=ctx.client_id,
        tenant_id=ctx.tenant_id,
        auth_url=ctx.auth_url,
        token_url=ctx.token_url,
        interactive_mode=ctx.interactive_mode or "console",
    )
    ctx.auth_payload = AuthManager(auth_cfg).authenticate()

    if ctx.bundled_impl:
        if ctx.protocol == "pop3":
            client = POP3Client(ctx.host, ctx.port, use_ssl=ctx.use_ssl, starttls=ctx.starttls)
            client.connect(ctx.username, ctx.auth_payload)
        elif ctx.protocol == "imap4":
            client = IMAP4Client(ctx.host, ctx.port, use_ssl=ctx.use_ssl, starttls=ctx.starttls)
            client.connect(ctx.username, ctx.auth_payload)
        elif ctx.protocol == "jmap":
            client = JMAPClient(ctx.host)
            client.connect(ctx.username, ctx.auth_payload)
        elif ctx.protocol == "smtp":
            client = SMTPClient(ctx.host, ctx.port, use_ssl=ctx.use_ssl, starttls=ctx.starttls)
        else:
            raise ValueError(f"Unsupported protocol: {ctx.protocol}")
        ctx.client = client
        return client

    if ctx.protocol == "imap4":
        from imapclient import IMAPClient as ExternalIMAPClient

        ext = ExternalIMAPClient(ctx.host, port=ctx.port, ssl=ctx.use_ssl)
        if ctx.starttls:
            ext.starttls()
        if ctx.auth_payload["type"] == "xoauth2":
            ext.oauth2_login(ctx.username, ctx.auth_payload["secret"])
        else:
            ext.login(ctx.username, ctx.auth_payload["secret"])
        ctx.client = ext
        return ext

    if ctx.protocol == "jmap":
        from jmap_engine import JMAPClient as ExternalJMAPClient

        ext = ExternalJMAPClient(base_url=ctx.host, username=ctx.username, password=ctx.auth_payload["secret"])
        ext.connect()
        ctx.client = ext
        return ext

    if ctx.protocol == "pop3":
        client = POP3Client(ctx.host, ctx.port, use_ssl=ctx.use_ssl, starttls=ctx.starttls)
        client.connect(ctx.username, ctx.auth_payload)
        ctx.client = client
        return client

    if ctx.protocol == "smtp":
        client = SMTPClient(ctx.host, ctx.port, use_ssl=ctx.use_ssl, starttls=ctx.starttls)
        ctx.client = client
        return client

    raise ValueError(f"Unsupported protocol: {ctx.protocol}")


def load_thunderbird(ctx: RuntimeContext, profile_path: Optional[str] = None) -> ThunderbirdProfile:
    tb = ThunderbirdProfile(profile_path)
    if not ctx.bundled_impl:
        try:
            import pythonbird

            if hasattr(pythonbird, "discover_contacts"):
                extra = pythonbird.discover_contacts(str(tb.profile_dir))
                if isinstance(extra, (set, list)):
                    tb.contacts.update(c.lower() for c in extra if c)
        except Exception:
            pass
    ctx.tb = tb
    return tb

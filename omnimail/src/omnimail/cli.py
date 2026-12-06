import asyncio
from email.message import EmailMessage
from pathlib import Path
import sys
import click
from email import policy
from email.parser import BytesParser

from .auth import AuthConfig, AuthManager
from .backends import RuntimeContext, connect_backend, load_thunderbird
from .crypto import CryptoEngine
from .protocols import IMAP4Client, JMAPClient, POP3Client, SMTPClient, format_message_summary
from .repl import OmniMailREPL
from .sieve_proxy import SieveTranslatorExecutor, VirtualManageSieveServer, spawn_background_sieve_server
from .backends import RuntimeContext, apply_security_mode, connect_backend, load_thunderbird


def common_connection_options(f):
    f = click.option(
        "--security",
        "--tls-mode",
        "security_mode",
        type=click.Choice(["plaintext", "tls", "starttls"], case_sensitive=False),
        default=None,
        help="Transport security: plaintext, tls, or starttls (prompted if omitted)",
    )(f)
    f = click.option("--username", "-u", default=None, help="Account username/email (prompted if omitted)")(f)
    f = click.option(
        "--auth-method",
        type=click.Choice(["plain", "encrypted", "oauth2_browser", "oauth2_device", "push_number"]),
        default=None,
    )(f)
    f = click.option("--password", "-p", default=None, help="Password (if plain)")(f)
    f = click.option("--client-id", default=None, help="OAuth2 Client ID")(f)
    f = click.option("--tenant-id", default="common", help="OAuth2 Tenant ID")(f)
    f = click.option("--auth-url", default=None, help="OAuth2 Authorization Endpoint")(f)
    f = click.option("--token-url", default=None, help="OAuth2 Token Endpoint")(f)
    f = click.option(
        "--interactive",
        type=click.Choice(["browser", "console"]),
        default=None,
        help="Open browser or prompt in console",
    )(f)
    return f


def build_runtime_context(
    protocol: str | None,
    host: str | None,
    port: int | None,
    bundled_impl: bool,
    kwargs: dict,
    starttls: bool = False,
) -> RuntimeContext:
    security_mode = kwargs.get("security_mode")
    if not security_mode and starttls:
        security_mode = "starttls"

    ctx = RuntimeContext(
        bundled_impl=bundled_impl,
        protocol=protocol,
        host=host,
        port=port,
        security_mode=security_mode,
        username=kwargs.get("username"),
        auth_method=kwargs.get("auth_method"),
        interactive_mode=kwargs.get("interactive"),
        password=kwargs.get("password"),
        client_id=kwargs.get("client_id"),
        tenant_id=kwargs.get("tenant_id", "common"),
        auth_url=kwargs.get("auth_url"),
        token_url=kwargs.get("token_url"),
    )
    if ctx.security_mode:
        apply_security_mode(ctx)
    return ctx


@click.group()
@click.option("--bundled-impl", is_flag=True, default=False, help="Use built-in implementations instead of external libraries.")
@click.pass_context
def main(ctx, bundled_impl):
    """OmniMail: POP3, IMAP4, JMAP, SMTP, GPG/S-MIME, Thunderbird & Virtual Sieve CLI."""
    ctx.ensure_object(dict)
    ctx.obj["bundled_impl"] = bundled_impl


@main.command("repl")
@click.option("--protocol", type=click.Choice(["pop3", "imap4", "jmap", "smtp"]), default=None)
@click.option("--host", default=None)
@click.option("--port", type=int, default=None)
@common_connection_options
@click.pass_context
def repl_cmd(ctx, protocol, host, port, **kwargs):
    """Start interactive REPL mode."""
    rt = build_runtime_context(protocol, host, port, ctx.obj["bundled_impl"], kwargs)
    OmniMailREPL(rt).run()


@main.command("fetch")
@click.option("--protocol", type=click.Choice(["pop3", "imap4", "jmap"]), default=None)
@click.option("--host", default=None, help="Mail server host or JMAP well-known URL")
@click.option("--port", type=int, default=None)
@click.option("--starttls", is_flag=True)
@click.option("--folder", default="INBOX")
@click.option("--decrypt-gpg", is_flag=True)
@click.option("--gnupg-home", default=None)
@common_connection_options
@click.pass_context
def fetch_cmd(ctx, protocol, host, port, starttls, folder, decrypt_gpg, gnupg_home, **kwargs):
    """Fetch messages and list server extensions."""
    rt = build_runtime_context(protocol, host, port, ctx.obj["bundled_impl"], kwargs, starttls=starttls)
    client = connect_backend(rt)
    crypto = CryptoEngine(gnupg_home=gnupg_home) if decrypt_gpg else None
    if crypto:
        crypto.unlock_gpg_keyring()

    if rt.protocol == "pop3":
        for num, uidl in client.list_messages()[:10]:
            raw = client.fetch_message(num)
            dec = crypto.gpg_decrypt(raw.decode(errors="replace")) if crypto else None
            click.echo(format_message_summary(raw, f"#{num} | {uidl}", dec))
        client.close()

    elif rt.protocol == "imap4":
        if rt.bundled_impl:
            for uid in client.search_uids(folder)[:10]:
                raw = client.fetch_raw(folder, uid)
                dec = crypto.gpg_decrypt(raw.decode(errors="replace")) if crypto else None
                click.echo(format_message_summary(raw, f"UID {uid}", dec))
            client.close()
        else:
            client.select_folder(folder)
            uids = client.search("ALL")[:10]
            fetched = client.fetch(uids, ["RFC822"]) if uids else {}
            for uid in uids:
                raw = fetched[uid][b"RFC822"]
                dec = crypto.gpg_decrypt(raw.decode(errors="replace")) if crypto else None
                click.echo(format_message_summary(raw, f"UID {uid}", dec))
            client.logout()

    elif rt.protocol == "jmap":
        if rt.bundled_impl:
            for mail in client.query_and_get_emails(limit=10):
                frm = ", ".join(a.get("email", "") for a in (mail.get("from") or [])) or "<unknown>"
                to = ", ".join(a.get("email", "") for a in (mail.get("to") or [])) or "<unknown>"
                subj = mail.get("subject") or "<no subject>"
                size = mail.get("size", "?")
                click.echo(f"[{mail['id']}] Size: {size} B | From: {frm} | To: {to} | Subject: {subj}")
        else:
            mailboxes = client.get_mailboxes()
            inbox = next((m for m in mailboxes if m.get("role") == "inbox"), mailboxes[0] if mailboxes else None)
            if inbox:
                for eid in client.query_emails(in_mailbox=inbox["id"], limit=10):
                    click.echo(f"[{eid}]")

    elif rt.protocol == "jmap":
        if rt.bundled_impl:
            for mail in client.query_and_get_emails(limit=10):
                click.echo(f"[{mail['id']}] {mail.get('subject')}")
        else:
            mailboxes = client.get_mailboxes()
            inbox = next((m for m in mailboxes if m.get("role") == "inbox"), mailboxes[0] if mailboxes else None)
            if inbox:
                for eid in client.query_emails(in_mailbox=inbox["id"], limit=10):
                    click.echo(f"[{eid}]")


@main.command("send")
@click.option("--host", default=None)
@click.option("--port", type=int, default=587)
@click.option("--ssl", "use_ssl", is_flag=True)
@click.option("--to", "recipient", default=None)
@click.option("--subject", default=None)
@click.option("--body", default=None)
@click.option("--gpg-sign", default=None, help="GPG signer key ID/email")
@click.option("--gpg-encrypt", is_flag=True, help="Encrypt with GPG for recipient")
@click.option("--smime-cert", default=None, help="Path to S/MIME cert PEM")
@click.option("--smime-key", default=None, help="Path to S/MIME private key PEM")
@common_connection_options
@click.pass_context
def send_cmd(ctx, host, port, use_ssl, recipient, subject, body, gpg_sign, gpg_encrypt, smime_cert, smime_key, **kwargs):
    """Send email via SMTP with optional GPG or S/MIME signing/encryption."""
    rt = build_runtime_context("smtp", host, port, ctx.obj["bundled_impl"], kwargs, use_ssl=use_ssl, starttls=not use_ssl)
    connect_backend(rt)

    recipient = recipient or click.prompt("To")
    subject = subject or click.prompt("Subject")
    body = body or click.prompt("Body")

    msg = EmailMessage()
    msg["From"] = rt.username
    msg["To"] = recipient
    msg["Subject"] = subject

    if gpg_encrypt or gpg_sign:
        crypto = CryptoEngine()
        if gpg_sign:
            crypto.unlock_gpg_keyring(gpg_sign)
        if gpg_encrypt:
            cipher = crypto.gpg_encrypt_sign(body, [recipient], signer=gpg_sign)
            msg.set_content(cipher)
        else:
            signed = crypto.gpg.sign(body, keyid=gpg_sign, passphrase=crypto.gpg_passphrase)
            msg.set_content(str(signed))
    else:
        msg.set_content(body)

    if smime_cert and smime_key:
        smime_bytes = CryptoEngine.smime_sign(msg, smime_cert, smime_key)
        raw_msg = EmailMessage()
        raw_msg["From"] = rt.username
        raw_msg["To"] = recipient
        raw_msg["Subject"] = subject
        raw_msg.set_payload(smime_bytes)
        msg = raw_msg

    SMTPClient(rt.host, rt.port, use_ssl=rt.use_ssl, starttls=rt.starttls).send(rt.username, rt.auth_payload, msg)
    click.echo("Message sent successfully.")


@main.command("tb-apply")
@click.option("--profile", default=None, help="Path to Thunderbird profile directory")
@click.option("--rules-file", default=None, help="Explicit path to msgFilterRules.dat")
@click.option("--host", default=None, help="IMAP4 server host")
@click.option("--port", type=int, default=993)
@click.option("--folder", default="INBOX", help="Target folder to apply rules")
@click.option("--recursive", is_flag=True, help="Recursively apply rules to all subfolders")
@common_connection_options
@click.pass_context
def tb_apply_cmd(ctx, profile, rules_file, host, port, folder, recursive, **kwargs):
    """Apply Thunderbird msgFilterRules.dat & address book rules to an IMAP folder."""
    rt = build_runtime_context("imap4", host, port, ctx.obj["bundled_impl"], kwargs)
    tb = load_thunderbird(rt, profile)
    rules = tb.parse_filter_rules(rules_file)
    click.echo(f"Loaded {len(rules)} active Thunderbird rules and {len(tb.contacts)} contacts.")

    imap = connect_backend(rt)
    if rt.bundled_impl:
        folders_to_scan = [folder]
        if recursive:
            all_folders = imap.list_folders()
            folders_to_scan = [f for f in all_folders if f == folder or f.startswith(f"{folder}/") or f.startswith(f"{folder}.")]

        for target_folder in folders_to_scan:
            for uid in imap.search_uids(target_folder, "ALL"):
                raw = imap.fetch_raw(target_folder, uid)
                for rule in rules:
                    if tb.evaluate_rule(rule, raw):
                        for act in rule.actions:
                            if act.action_type == "Move to folder" and act.action_value:
                                imap.move_message(target_folder, uid, act.action_value.split("/")[-1])
                            elif act.action_type == "Delete":
                                imap.delete_message(target_folder, uid)
                            elif act.action_type == "Mark read":
                                imap.set_flags(target_folder, uid, r"(\Seen)", add=True)
        imap.close()
    else:
        folders_to_scan = [folder]
        if recursive:
            folders_to_scan = [name for _, _, name in imap.list_folders() if name == folder or name.startswith(f"{folder}/")]
        for target_folder in folders_to_scan:
            imap.select_folder(target_folder)
            uids = imap.search("ALL")
            fetched = imap.fetch(uids, ["RFC822"]) if uids else {}
            for uid in uids:
                raw = fetched[uid][b"RFC822"]
                for rule in rules:
                    if tb.evaluate_rule(rule, raw):
                        for act in rule.actions:
                            if act.action_type == "Move to folder" and act.action_value:
                                imap.move([uid], act.action_value.split("/")[-1])
                            elif act.action_type == "Delete":
                                imap.add_flags([uid], [b"\\Deleted"])
                                imap.expunge([uid])
                            elif act.action_type == "Mark read":
                                imap.add_flags([uid], [b"\\Seen"])
        imap.logout()


@main.command("sieve-server")
@click.option("--listen-host", default="127.0.0.1")
@click.option("--listen-port", type=int, default=4190)
@click.option("--mode", type=click.Choice(["foreground", "background"]), default="foreground")
@click.option("--backend-protocol", type=click.Choice(["imap4", "jmap", "pop3"]), default="imap4")
@click.option("--backend-host", default=None)
@click.option("--backend-port", type=int, default=993)
@click.option("--smtp-host", default=None)
@click.option("--smtp-port", type=int, default=587)
@click.option("--is-child", is_flag=True, hidden=True)
@common_connection_options
@click.pass_context
def sieve_server_cmd(ctx, listen_host, listen_port, mode, backend_protocol, backend_host, backend_port, smtp_host, smtp_port, is_child, **kwargs):
    """Start a Virtual ManageSieve server translating Sieve scripts to real mail actions."""
    if mode == "background" and not is_child:
        forwarded = [arg for arg in sys.argv[1:] if arg != "--mode=background"]
        if "--mode" in forwarded:
            idx = forwarded.index("--mode")
            del forwarded[idx:idx + 2]
        spawn_background_sieve_server([*forwarded, "--mode", "foreground", "--is-child"])
        return

    rt = build_runtime_context(backend_protocol, backend_host, backend_port, ctx.obj["bundled_impl"], kwargs)
    backend = connect_backend(rt)
    smtp = SMTPClient(smtp_host, smtp_port) if smtp_host else None

    executor = SieveTranslatorExecutor(backend, smtp_client=smtp, smtp_auth=rt.auth_payload, username=rt.username)
    storage = Path.home() / ".omnimail" / "sieve_scripts"

    srv = VirtualManageSieveServer(
        host=listen_host,
        port=listen_port,
        storage_dir=storage,
        on_script_activated=lambda script: executor.execute_script_on_mailbox(script, "INBOX"),
    )
    asyncio.run(srv.serve_forever())


if __name__ == "__main__":
    main()

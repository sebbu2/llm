import asyncio
from email.message import EmailMessage
from pathlib import Path
import sys
import click
from .auth import AuthConfig, AuthManager
from .crypto import CryptoEngine
from .protocols import IMAP4Client, JMAPClient, POP3Client, SMTPClient
from .sieve_proxy import SieveTranslatorExecutor, VirtualManageSieveServer, spawn_background_sieve_server
from .thunderbird import ThunderbirdProfile


def common_auth_options(f):
    f = click.option("--username", "-u", required=True, help="Account username/email")(f)
    f = click.option("--auth-method", type=click.Choice(["plain", "encrypted", "oauth2_browser", "oauth2_device", "push_number"]), default="plain")(f)
    f = click.option("--password", "-p", default=None, help="Password (if plain)")(f)
    f = click.option("--client-id", default=None, help="OAuth2 Client ID")(f)
    f = click.option("--tenant-id", default="common", help="OAuth2 Tenant ID")(f)
    f = click.option("--auth-url", default=None, help="OAuth2 Authorization Endpoint")(f)
    f = click.option("--token-url", default=None, help="OAuth2 Token Endpoint")(f)
    f = click.option("--interactive", type=click.Choice(["browser", "console"]), default="console", help="Open browser or prompt in console")(f)
    return f


def build_auth(kwargs) -> AuthManager:
    cfg = AuthConfig(
        method=kwargs["auth_method"],
        username=kwargs["username"],
        password=kwargs["password"],
        client_id=kwargs["client_id"],
        tenant_id=kwargs["tenant_id"],
        auth_url=kwargs["auth_url"],
        token_url=kwargs["token_url"],
        interactive_mode=kwargs["interactive"],
    )
    return AuthManager(cfg)


@click.group()
def main():
    """OmniMail: POP3, IMAP4, JMAP, SMTP, GPG/S-MIME, Thunderbird & Virtual Sieve CLI."""


@main.command("fetch")
@click.option("--protocol", type=click.Choice(["pop3", "imap4", "jmap"]), required=True)
@click.option("--host", required=True, help="Mail server host or JMAP well-known URL")
@click.option("--port", type=int, default=0)
@click.option("--starttls", is_flag=True)
@click.option("--folder", default="INBOX")
@click.option("--decrypt-gpg", is_flag=True)
@click.option("--gnupg-home", default=None)
@common_auth_options
def fetch_cmd(protocol, host, port, starttls, folder, decrypt_gpg, gnupg_home, **kwargs):
    """Fetch messages and list server extensions."""
    auth_payload = build_auth(kwargs).authenticate()
    crypto = CryptoEngine(gnupg_home=gnupg_home) if decrypt_gpg else None

    if protocol == "pop3":
        client = POP3Client(host, port or (110 if starttls else 995), use_ssl=not starttls, starttls=starttls)
        caps = client.connect(kwargs["username"], auth_payload)
        click.echo(f"POP3 Capabilities: {caps}")
        for num, uidl in client.list_messages()[:10]:
            raw = client.fetch_message(num)
            text = crypto.gpg_decrypt(raw.decode(errors="replace")) if crypto else raw[:200].decode(errors="replace")
            click.echo(f"[{num} | {uidl}] {text}")
        client.close()

    elif protocol == "imap4":
        client = IMAP4Client(host, port or (143 if starttls else 993), use_ssl=not starttls, starttls=starttls)
        caps = client.connect(kwargs["username"], auth_payload)
        click.echo(f"IMAP4 Capabilities: {caps}")
        for uid in client.search_uids(folder)[:10]:
            raw = client.fetch_raw(folder, uid)
            text = crypto.gpg_decrypt(raw.decode(errors="replace")) if crypto else raw[:200].decode(errors="replace")
            click.echo(f"[UID {uid}] {text}")
        client.close()

    elif protocol == "jmap":
        client = JMAPClient(host)
        session = client.connect(kwargs["username"], auth_payload)
        click.echo(f"JMAP Capabilities: {list(session.get('capabilities', {}).keys())}")
        for mail in client.query_and_get_emails(limit=10):
            click.echo(f"[{mail['id']}] {mail.get('subject')}")


@main.command("send")
@click.option("--host", required=True)
@click.option("--port", type=int, default=587)
@click.option("--ssl", "use_ssl", is_flag=True)
@click.option("--to", "recipient", required=True)
@click.option("--subject", required=True)
@click.option("--body", required=True)
@click.option("--gpg-sign", default=None, help="GPG signer key ID/email")
@click.option("--gpg-encrypt", is_flag=True, help="Encrypt with GPG for recipient")
@click.option("--smime-cert", default=None, help="Path to S/MIME cert PEM")
@click.option("--smime-key", default=None, help="Path to S/MIME private key PEM")
@common_auth_options
def send_cmd(host, port, use_ssl, recipient, subject, body, gpg_sign, gpg_encrypt, smime_cert, smime_key, **kwargs):
    """Send email via SMTP with optional GPG or S/MIME signing/encryption."""
    auth_payload = build_auth(kwargs).authenticate()
    msg = EmailMessage()
    msg["From"] = kwargs["username"]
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
        raw_msg["From"] = kwargs["username"]
        raw_msg["To"] = recipient
        raw_msg["Subject"] = subject
        raw_msg.set_payload(smime_bytes)
        msg = raw_msg

    smtp = SMTPClient(host, port, use_ssl=use_ssl, starttls=not use_ssl)
    smtp.send(kwargs["username"], auth_payload, msg)
    click.echo("Message sent successfully.")


@main.command("tb-apply")
@click.option("--profile", default=None, help="Path to Thunderbird profile directory")
@click.option("--rules-file", default=None, help="Explicit path to msgFilterRules.dat")
@click.option("--host", required=True, help="IMAP4 server host")
@click.option("--port", type=int, default=993)
@click.option("--folder", default="INBOX", help="Target folder to apply rules")
@click.option("--recursive", is_flag=True, help="Recursively apply rules to all subfolders")
@common_auth_options
def tb_apply_cmd(profile, rules_file, host, port, folder, recursive, **kwargs):
    """Apply Thunderbird msgFilterRules.dat & address book rules to an IMAP folder."""
    tb = ThunderbirdProfile(profile)
    rules = tb.parse_filter_rules(rules_file)
    click.echo(f"Loaded {len(rules)} active Thunderbird rules and {len(tb.contacts)} contacts.")

    auth_payload = build_auth(kwargs).authenticate()
    imap = IMAP4Client(host, port, use_ssl=True)
    imap.connect(kwargs["username"], auth_payload)

    folders_to_scan = [folder]
    if recursive:
        all_folders = imap.list_folders()
        folders_to_scan = [f for f in all_folders if f == folder or f.startswith(f"{folder}/") or f.startswith(f"{folder}.")]

    for target_folder in folders_to_scan:
        click.echo(f"Scanning folder: {target_folder}")
        for uid in imap.search_uids(target_folder, "ALL"):
            raw = imap.fetch_raw(target_folder, uid)
            for rule in rules:
                if tb.evaluate_rule(rule, raw):
                    click.echo(f"  Rule '{rule.name}' matched UID {uid}")
                    for act in rule.actions:
                        if act.action_type == "Move to folder" and act.action_value:
                            dest = act.action_value.split("/")[-1]
                            imap.move_message(target_folder, uid, dest)
                        elif act.action_type == "Delete":
                            imap.delete_message(target_folder, uid)
                        elif act.action_type == "Mark read":
                            imap.set_flags(target_folder, uid, r"(\Seen)", add=True)
    imap.close()


@main.command("sieve-server")
@click.option("--listen-host", default="127.0.0.1")
@click.option("--listen-port", type=int, default=4190)
@click.option("--mode", type=click.Choice(["foreground", "background"]), default="foreground")
@click.option("--backend-protocol", type=click.Choice(["imap4", "jmap", "pop3"]), default="imap4")
@click.option("--backend-host", required=True)
@click.option("--backend-port", type=int, default=993)
@click.option("--smtp-host", default=None)
@click.option("--smtp-port", type=int, default=587)
@click.option("--is-child", is_flag=True, hidden=True)
@common_auth_options
def sieve_server_cmd(listen_host, listen_port, mode, backend_protocol, backend_host, backend_port, smtp_host, smtp_port, is_child, **kwargs):
    """Start a Virtual ManageSieve server translating Sieve scripts to real mail actions."""
    if mode == "background" and not is_child:
        forwarded = [arg for arg in sys.argv[1:] if arg != "--mode=background"]
        if "--mode" in forwarded:
            idx = forwarded.index("--mode")
            del forwarded[idx:idx + 2]
        spawn_background_sieve_server([*forwarded, "--mode", "foreground", "--is-child"])
        return

    auth_payload = build_auth(kwargs).authenticate()
    imap = IMAP4Client(backend_host, backend_port, use_ssl=True)
    imap.connect(kwargs["username"], auth_payload)
    smtp = SMTPClient(smtp_host, smtp_port) if smtp_host else None

    executor = SieveTranslatorExecutor(imap, smtp_client=smtp, smtp_auth=auth_payload, username=kwargs["username"])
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

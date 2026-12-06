import asyncio
import os
import re
import subprocess
import sys
from email import policy
from email.message import EmailMessage
from email.parser import BytesParser
from pathlib import Path
from typing import Callable, Optional
import click


class SieveTranslatorExecutor:
    """Evaluates Sieve scripts and translates actions to IMAP/JMAP/POP3/SMTP backend calls."""

    def __init__(self, backend_client, smtp_client=None, smtp_auth=None, username: str = ""):
        self.backend = backend_client
        self.smtp = smtp_client
        self.smtp_auth = smtp_auth
        self.username = username

    def execute_script_on_mailbox(self, script_text: str, folder: str = "INBOX"):
        # Parse simple Sieve if/elsif rules: if header :contains "Subject" "Alert" { fileinto "Alerts"; }
        rules = re.findall(
            r'if\s+(?:header\s+:(\w+)\s+"([^"]+)"\s+"([^"]+)"|address\s+:(\w+)\s+"([^"]+)"\s+"([^"]+)")\s*\{([^}]+)\}',
            script_text,
            re.IGNORECASE | re.DOTALL,
        )
        if not hasattr(self.backend, "search_uids"):
            return  # Extendable for JMAP/POP3 iteration

        uids = self.backend.search_uids(folder, "ALL")
        for uid in uids:
            raw = self.backend.fetch_raw(folder, uid)
            msg = BytesParser(policy=policy.default).parsebytes(raw)

            for match in rules:
                comp = (match[0] or match[3]).lower()
                hdr_name = match[1] or match[4]
                pattern = (match[2] or match[5]).lower()
                actions_block = match[6]

                hdr_val = str(msg.get(hdr_name, "")).lower()
                matched = (pattern in hdr_val) if comp == "contains" else (pattern == hdr_val.strip())
                if not matched:
                    continue

                if m := re.search(r'fileinto\s+"([^"]+)"', actions_block):
                    self.backend.move_message(folder, uid, m.group(1))
                elif m := re.search(r'addflag\s+"([^"]+)"', actions_block):
                    self.backend.set_flags(folder, uid, m.group(1), add=True)
                elif "discard" in actions_block:
                    self.backend.delete_message(folder, uid)
                elif (m := re.search(r'redirect\s+"([^"]+)"', actions_block)) and self.smtp:
                    fwd = EmailMessage()
                    fwd["From"] = self.username
                    fwd["To"] = m.group(1)
                    fwd["Subject"] = f"Fwd: {msg.get('Subject', '')}"
                    fwd.set_content(msg.get_payload(decode=True) or b"", maintype="message", subtype="rfc822")
                    self.smtp.send(self.username, self.smtp_auth, fwd)


class VirtualManageSieveServer:
    """RFC 5804 ManageSieve Protocol Server bridging Sieve clients to real mail servers."""

    def __init__(self, host: str, port: int, storage_dir: Path, on_script_activated: Optional[Callable[[str], None]] = None):
        self.host = host
        self.port = port
        self.storage_dir = storage_dir
        self.storage_dir.mkdir(parents=True, exist_ok=True)
        self.active_script: Optional[str] = None
        self.on_script_activated = on_script_activated

    def _banner(self) -> str:
        return (
            '"IMPLEMENTATION" "OmniMail Virtual ManageSieve 1.0"\r\n'
            '"SIEVE" "fileinto reject envelope vacation imap4flags notify subaddress relational comparator-i;ascii-numeric"\r\n'
            '"SASL" "PLAIN"\r\n'
            '"VERSION" "1.0"\r\n'
            'OK "OmniMail ManageSieve ready"\r\n'
        )

    async def handle_client(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter):
        writer.write(self._banner().encode("utf-8"))
        await writer.drain()

        while not reader.at_eof():
            line_bytes = await reader.readline()
            if not line_bytes:
                break
            line = line_bytes.decode("utf-8", errors="replace").strip()
            if not line:
                continue

            parts = line.split(" ", 2)
            cmd = parts[0].upper()

            if cmd == "CAPABILITY":
                writer.write(self._banner().encode("utf-8"))
            elif cmd == "AUTHENTICATE":
                # Accept SASL PLAIN local token
                if len(parts) < 3:
                    await reader.readline()
                writer.write(b'OK "Authenticated"\r\n')
            elif cmd == "LISTSCRIPTS":
                for p in self.storage_dir.glob("*.sieve"):
                    active_tag = " ACTIVE" if p.stem == self.active_script else ""
                    writer.write(f'"{p.stem}"{active_tag}\r\n'.encode("utf-8"))
                writer.write(b"OK\r\n")
            elif cmd == "PUTSCRIPT":
                # PUTSCRIPT "name" {size+}
                name = parts[1].strip('"')
                size = int(re.search(r"\{(\d+)\+?\}", parts[2]).group(1))
                script_bytes = await reader.readexactly(size)
                await reader.readline()  # trailing CRLF
                (self.storage_dir / f"{name}.sieve").write_bytes(script_bytes)
                writer.write(b"OK\r\n")
            elif cmd == "GETSCRIPT":
                name = parts[1].strip('"')
                p = self.storage_dir / f"{name}.sieve"
                if p.exists():
                    data = p.read_bytes()
                    writer.write(f"{{{len(data)}}}\r\n".encode("utf-8") + data + b"\r\nOK\r\n")
                else:
                    writer.write(b'NO "Script not found"\r\n')
            elif cmd == "SETACTIVE":
                name = parts[1].strip('"')
                self.active_script = name or None
                if name and (self.storage_dir / f"{name}.sieve").exists() and self.on_script_activated:
                    script_content = (self.storage_dir / f"{name}.sieve").read_text(encoding="utf-8")
                    self.on_script_activated(script_content)
                writer.write(b"OK\r\n")
            elif cmd == "DELETESCRIPT":
                name = parts[1].strip('"')
                p = self.storage_dir / f"{name}.sieve"
                if p.exists():
                    p.unlink()
                    writer.write(b"OK\r\n")
                else:
                    writer.write(b'NO "No such script"\r\n')
            elif cmd == "HAVESPACE":
                writer.write(b"OK\r\n")
            elif cmd == "NOOP":
                writer.write(b"OK\r\n")
            elif cmd == "LOGOUT":
                writer.write(b'OK "Bye"\r\n')
                await writer.drain()
                break
            else:
                writer.write(b'NO "Unsupported command"\r\n')

            await writer.drain()
        writer.close()

    async def serve_forever(self):
        server = await asyncio.start_server(self.handle_client, self.host, self.port)
        click.echo(f"Virtual ManageSieve server listening on {self.host}:{self.port}")
        async with server:
            await server.serve_forever()


def spawn_background_sieve_server(args: list[str]):
    """Detaches a background process on Windows or POSIX."""
    kwargs = {"stdout": subprocess.DEVNULL, "stderr": subprocess.DEVNULL, "stdin": subprocess.DEVNULL}
    if os.name == "nt":
        kwargs["creationflags"] = subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP
    else:
        kwargs["start_new_session"] = True
    proc = subprocess.Popen([sys.executable, *args], **kwargs)
    click.echo(f"Virtual ManageSieve server started in background (PID: {proc.pid})")

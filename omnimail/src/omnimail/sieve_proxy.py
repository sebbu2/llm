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
from dataclasses import dataclass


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


@dataclass
class SieveRuleRecord:
    name: str
    path: Path
    active: bool
    content: str


class SieveRuleManager:
    """Manages local Sieve script files (.sieve) and active script state."""

    def __init__(self, storage_dir: Optional[Path] = None):
        self.storage_dir = storage_dir or (Path.home() / ".omnimail" / "sieve_scripts")
        self.storage_dir.mkdir(parents=True, exist_ok=True)
        self.active_file = self.storage_dir / ".active"

    def get_active_name(self) -> Optional[str]:
        if self.active_file.exists():
            val = self.active_file.read_text(encoding="utf-8").strip()
            return val or None
        return None

    def set_active(self, name: Optional[str]) -> None:
        if name:
            self.active_file.write_text(name, encoding="utf-8")
        elif self.active_file.exists():
            self.active_file.unlink()

    def _script_path(self, name: str) -> Path:
        safe = re.sub(r"[^A-Za-z0-9_.-]", "_", name.strip())
        if not safe.endswith(".sieve"):
            safe = f"{safe}.sieve"
        return self.storage_dir / safe

    def list_rules(self) -> list[SieveRuleRecord]:
        active = self.get_active_name()
        rules: list[SieveRuleRecord] = []
        for p in sorted(self.storage_dir.glob("*.sieve")):
            stem = p.stem
            rules.append(
                SieveRuleRecord(
                    name=stem,
                    path=p,
                    active=(stem == active),
                    content=p.read_text(encoding="utf-8", errors="replace"),
                )
            )
        return rules

    def get_rule(self, name: str) -> SieveRuleRecord:
        p = self._script_path(name)
        if not p.exists():
            raise FileNotFoundError(f"Sieve rule '{name}' not found at {p}")
        return SieveRuleRecord(
            name=p.stem,
            path=p,
            active=(p.stem == self.get_active_name()),
            content=p.read_text(encoding="utf-8", errors="replace"),
        )

    @staticmethod
    def build_sieve_script(
        match_kind: str,
        field_or_header: str,
        comparator: str,
        pattern: str,
        action_type: str,
        action_target: Optional[str] = None,
    ) -> str:
        """Builds a standard Sieve rule script from structured fields."""
        test_clause = (
            f'address :{comparator} "{field_or_header}" "{pattern}"'
            if match_kind.lower() == "address"
            else f'header :{comparator} "{field_or_header}" "{pattern}"'
        )
        act = action_type.lower()
        if act == "fileinto":
            action_stmt = f'fileinto "{action_target or "Archive"}";'
        elif act == "redirect":
            action_stmt = f'redirect "{action_target or ""}";'
        elif act == "addflag":
            action_stmt = f'addflag "{action_target or "\\\\Flagged"}";'
        elif act == "removeflag":
            action_stmt = f'removeflag "{action_target or "\\\\Seen"}";'
        elif act == "discard":
            action_stmt = "discard;"
        else:
            action_stmt = "keep;"

        return (
            'require ["fileinto", "imap4flags"];\r\n\r\n'
            f"if {test_clause} {{\r\n"
            f"    {action_stmt}\r\n"
            "}\r\n"
        )

    def create_rule(self, name: str, content: str, activate: bool = False) -> SieveRuleRecord:
        p = self._script_path(name)
        p.write_text(content, encoding="utf-8")
        if activate:
            self.set_active(p.stem)
        return self.get_rule(p.stem)

    def modify_rule(self, name: str, content: str, new_name: Optional[str] = None, activate: Optional[bool] = None) -> SieveRuleRecord:
        old_rec = self.get_rule(name)
        target_path = self._script_path(new_name) if new_name else old_rec.path
        target_path.write_text(content, encoding="utf-8")
        if new_name and target_path != old_rec.path and old_rec.path.exists():
            old_rec.path.unlink()
            if self.get_active_name() == old_rec.name:
                self.set_active(target_path.stem)
        if activate is True:
            self.set_active(target_path.stem)
        elif activate is False and self.get_active_name() == target_path.stem:
            self.set_active(None)
        return self.get_rule(target_path.stem)

    def delete_rule(self, name: str) -> None:
        rec = self.get_rule(name)
        rec.path.unlink()
        if self.get_active_name() == rec.name:
            self.set_active(None)

from dataclasses import dataclass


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

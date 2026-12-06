import configparser
import os
import re
import sqlite3
from dataclasses import dataclass, field
from email import policy
from email.parser import BytesParser
from email.utils import parseaddr
from pathlib import Path
from typing import Optional


@dataclass
class FilterCondition:
    field_name: str
    operator: str
    value: str


@dataclass
class FilterAction:
    action_type: str
    action_value: Optional[str] = None


@dataclass
class ThunderbirdRule:
    name: str
    enabled: bool
    rule_type: str
    match_all: bool  # True = AND, False = OR
    conditions: list[FilterCondition] = field(default_factory=list)
    actions: list[FilterAction] = field(default_factory=list)


class ThunderbirdProfile:
    def __init__(self, profile_path: Optional[str] = None):
        self.profile_dir = Path(profile_path) if profile_path else self._discover_default_profile()
        self.contacts: set[str] = set()
        self.address_books: dict[str, set[str]] = {}
        self._load_address_books()

    @staticmethod
    def _discover_default_profile() -> Path:
        if os.name == "nt":
            base = Path(os.environ.get("APPDATA", "")) / "Thunderbird"
        elif os.uname().sysname == "Darwin":
            base = Path.home() / "Library" / "Thunderbird"
        else:
            base = Path.home() / ".thunderbird"

        ini_path = base / "profiles.ini"
        if not ini_path.exists():
            raise FileNotFoundError(f"Thunderbird profiles.ini not found at {ini_path}")

        cfg = configparser.ConfigParser()
        cfg.read(ini_path, encoding="utf-8")
        for section in cfg.sections():
            if section.startswith("Profile") and cfg.get(section, "Default", fallback="0") == "1":
                rel = cfg.get(section, "IsRelative", fallback="1") == "1"
                p = cfg.get(section, "Path")
                return (base / p) if rel else Path(p)
        raise FileNotFoundError("No default Thunderbird profile found.")

    def _load_address_books(self):
        """Loads contacts from abook*.sqlite and history.sqlite."""
        for db_file in self.profile_dir.glob("*.sqlite"):
            if not (db_file.name.startswith("abook") or db_file.name.startswith("history")):
                continue
            emails = set()
            try:
                conn = sqlite3.connect(f"file:{db_file}?mode=ro", uri=True)
                cur = conn.cursor()
                # Thunderbird SQLite address book schema (properties table)
                cur.execute("SELECT value FROM properties WHERE name IN ('PrimaryEmail', 'SecondEmail')")
                for (val,) in cur.fetchall():
                    if val:
                        emails.add(val.strip().lower())
                conn.close()
            except sqlite3.Error:
                pass
            self.address_books[db_file.name] = emails
            self.contacts.update(emails)

    def parse_filter_rules(self, rules_path: Optional[str] = None) -> list[ThunderbirdRule]:
        target = Path(rules_path) if rules_path else next(self.profile_dir.rglob("msgFilterRules.dat"), None)
        if not target or not target.exists():
            raise FileNotFoundError("msgFilterRules.dat not found.")

        text = target.read_text(encoding="utf-8", errors="replace")
        rules: list[ThunderbirdRule] = []
        current: Optional[ThunderbirdRule] = None

        for raw_line in text.splitlines():
            line = raw_line.strip()
            if not line or line.startswith("version=") or line.startswith("logging="):
                continue

            if line.startswith("name="):
                if current:
                    rules.append(current)
                name = line.split("=", 1)[1].strip('"')
                current = ThunderbirdRule(name=name, enabled=True, rule_type="17", match_all=True)
            elif current:
                if line.startswith("enabled="):
                    current.enabled = line.split("=", 1)[1].strip('"').lower() == "yes"
                elif line.startswith("type="):
                    current.rule_type = line.split("=", 1)[1].strip('"')
                elif line.startswith("action="):
                    act = line.split("=", 1)[1].strip('"')
                    current.actions.append(FilterAction(action_type=act))
                elif line.startswith("actionValue="):
                    val = line.split("=", 1)[1].strip('"')
                    if current.actions:
                        current.actions[-1].action_value = val
                elif line.startswith("condition="):
                    cond_str = line.split("=", 1)[1].strip('"')
                    current.match_all = cond_str.startswith("AND")
                    # Parse tuples like (from,contains,alice@example.com)
                    for grp in re.findall(r"\(([^)]+)\)", cond_str):
                        parts = [p.strip() for p in grp.split(",", 2)]
                        if len(parts) == 3:
                            current.conditions.append(FilterCondition(parts[0], parts[1], parts[2]))

        if current:
            rules.append(current)
        return [r for r in rules if r.enabled]

    def evaluate_rule(self, rule: ThunderbirdRule, raw_email: bytes) -> bool:
        msg = BytesParser(policy=policy.default).parsebytes(raw_email)
        results = []

        for cond in rule.conditions:
            fld = cond.field_name.lower()
            op = cond.operator.lower()
            val = cond.value.lower()

            if fld == "body":
                body_part = msg.get_body(preferencelist=("plain", "html"))
                haystack = (body_part.get_content() if body_part else "").lower()
            elif fld == "all addresses":
                haystack = " ".join(str(msg.get(h, "")) for h in ("From", "To", "Cc", "Bcc")).lower()
            else:
                haystack = str(msg.get(cond.field_name, "")).lower()

            if op == "contains":
                results.append(val in haystack)
            elif op == "doesn't contain":
                results.append(val not in haystack)
            elif op == "is":
                results.append(haystack.strip() == val)
            elif op == "isn't":
                results.append(haystack.strip() != val)
            elif op == "begins with":
                results.append(haystack.startswith(val))
            elif op == "ends with":
                results.append(haystack.endswith(val))
            elif op in ("is in ab", "isn't in ab"):
                _, addr = parseaddr(haystack)
                addr = addr.lower()
                # Check specific address book URI if provided, else all loaded contacts
                book_name = os.path.basename(val).replace(".mab", ".sqlite")
                pool = self.address_books.get(book_name, self.contacts)
                in_book = addr in pool
                results.append(in_book if op == "is in ab" else not in_book)
            else:
                results.append(False)

        if not results:
            return False
        return all(results) if rule.match_all else any(results)

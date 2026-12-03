import hashlib
import io
import json
import os
import plistlib
import shutil
import sqlite3
import tarfile
import tempfile
import threading
import tkinter as tk
import zipfile
import zlib
from pathlib import Path
from tkinter import filedialog, messagebox, simpledialog, ttk

try:
    from iphone_backup_decrypt import EncryptedBackup
    HAS_DECRYPT_LIB = True
except ImportError:
    HAS_DECRYPT_LIB = False

try:
    from pyicloud import PyiCloudService
    HAS_PYICLOUD = True
except ImportError:
    HAS_PYICLOUD = False

try:
    from cryptography.hazmat.primitives import hashes
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
    from cryptography.hazmat.primitives.kdf.pbkdf2 import PBKDF2HMAC
    HAS_CRYPTO = True
except ImportError:
    HAS_CRYPTO = False


class PasswordDialog(tk.Toplevel):
    """Modal password prompt with show/hide toggle."""

    def __init__(self, parent, title: str, prompt: str):
        super().__init__(parent)
        self.title(title)
        self.resizable(False, False)
        self.transient(parent)
        self.grab_set()

        self.password = None

        ttk.Label(self, text=prompt, wraplength=400).pack(padx=15, pady=(15, 8), anchor="w")

        self.pw_var = tk.StringVar()
        entry = ttk.Entry(self, textvariable=self.pw_var, show="*", width=44)
        entry.pack(padx=15, pady=4)
        entry.focus_set()

        self.show_var = tk.BooleanVar(value=False)
        ttk.Checkbutton(
            self,
            text="Show password",
            variable=self.show_var,
            command=lambda: entry.configure(show="" if self.show_var.get() else "*"),
        ).pack(padx=15, pady=(2, 10), anchor="w")

        btn_frame = ttk.Frame(self)
        btn_frame.pack(padx=15, pady=(0, 15), fill=tk.X)

        ttk.Button(btn_frame, text="Cancel", command=self._cancel).pack(side=tk.RIGHT, padx=(5, 0))
        ttk.Button(btn_frame, text="Unlock Backup", command=self._submit).pack(side=tk.RIGHT)

        self.bind("<Return>", lambda _e: self._submit())
        self.bind("<Escape>", lambda _e: self._cancel())
        self.wait_window(self)

    def _submit(self):
        self.password = self.pw_var.get()
        self.destroy()

    def _cancel(self):
        self.password = None
        self.destroy()


class AppleBackupExplorer(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Windows Apple & Android Backup Explorer")
        self.geometry("1140x730")

        self.backups = []
        self.current_backup = None
        self.decrypted_ios_backup = None
        self.temp_dir = None
        self.file_records = []

        self.protocol("WM_DELETE_WINDOW", self._on_close)
        self._build_ui()
        self.scan_default_backups()

    def _cleanup_temp_session(self):
        self.decrypted_ios_backup = None
        if self.temp_dir and os.path.exists(self.temp_dir):
            shutil.rmtree(self.temp_dir, ignore_errors=True)
        self.temp_dir = None

    def _on_close(self):
        self._cleanup_temp_session()
        self.destroy()

    def _build_ui(self):
        notebook = ttk.Notebook(self)
        notebook.pack(fill=tk.BOTH, expand=True, padx=10, pady=10)

        # --- TAB 1: BACKUPS (iOS + ANDROID + CUSTOM) ---
        local_tab = ttk.Frame(notebook)
        notebook.add(local_tab, text="Local & Custom Backups (Apple / ADB / Helium / Google)")

        top_frame = ttk.LabelFrame(local_tab, text="Detected & Added Backups")
        top_frame.pack(fill=tk.X, padx=5, pady=5)

        btn_bar = ttk.Frame(top_frame)
        btn_bar.pack(fill=tk.X, padx=5, pady=5)

        ttk.Button(btn_bar, text="Rescan Default Paths", command=self.scan_default_backups).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_bar, text="Add Custom Folder...", command=self.add_custom_folder).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_bar, text="Add Backup File (.ab / .zip / .tar)...", command=self.add_custom_file).pack(
            side=tk.LEFT, padx=2
        )
        ttk.Button(btn_bar, text="Open Location in Explorer", command=self.open_in_explorer).pack(side=tk.LEFT, padx=2)

        self.path_status_var = tk.StringVar(value="Scanning...")
        ttk.Label(btn_bar, textvariable=self.path_status_var, foreground="gray").pack(side=tk.RIGHT, padx=5)

        cols = ("platform", "name", "version", "date", "encrypted", "source", "target")
        self.backup_tree = ttk.Treeview(top_frame, columns=cols, show="headings", height=6)
        self.backup_tree.heading("platform", text="Platform / Type")
        self.backup_tree.heading("name", text="Device / Backup Name")
        self.backup_tree.heading("version", text="OS / Format")
        self.backup_tree.heading("date", text="Date")
        self.backup_tree.heading("encrypted", text="Encrypted")
        self.backup_tree.heading("source", text="Source")
        self.backup_tree.heading("target", text="Path / UDID")

        self.backup_tree.column("platform", width=155)
        self.backup_tree.column("name", width=180)
        self.backup_tree.column("version", width=115)
        self.backup_tree.column("date", width=145)
        self.backup_tree.column("encrypted", width=90)
        self.backup_tree.column("source", width=170)
        self.backup_tree.column("target", width=270)
        self.backup_tree.pack(fill=tk.X, padx=5, pady=5)
        self.backup_tree.bind("<<TreeviewSelect>>", self.on_backup_selected)

        browser_frame = ttk.LabelFrame(local_tab, text="Backup Contents Browser")
        browser_frame.pack(fill=tk.BOTH, expand=True, padx=5, pady=5)

        filter_bar = ttk.Frame(browser_frame)
        filter_bar.pack(fill=tk.X, padx=5, pady=5)

        ttk.Label(filter_bar, text="Filter (Domain / Package / Path):").pack(side=tk.LEFT)
        self.search_var = tk.StringVar()
        self.search_var.trace_add("write", lambda *_: self.filter_files())
        ttk.Entry(filter_bar, textvariable=self.search_var, width=42).pack(side=tk.LEFT, padx=5)

        ttk.Button(filter_bar, text="Extract Selected File...", command=self.extract_selected_file).pack(
            side=tk.RIGHT, padx=2
        )
        self.file_count_var = tk.StringVar(value="0 files")
        ttk.Label(filter_bar, textvariable=self.file_count_var).pack(side=tk.RIGHT, padx=10)

        f_cols = ("domain", "path", "meta")
        self.file_tree = ttk.Treeview(browser_frame, columns=f_cols, show="headings")
        self.file_tree.heading("domain", text="Domain / Package / Container")
        self.file_tree.heading("path", text="File Path Inside Backup")
        self.file_tree.heading("meta", text="Storage ID / Size")

        self.file_tree.column("domain", width=250)
        self.file_tree.column("path", width=560)
        self.file_tree.column("meta", width=280)

        scrollbar = ttk.Scrollbar(browser_frame, orient=tk.VERTICAL, command=self.file_tree.yview)
        self.file_tree.configure(yscrollcommand=scrollbar.set)
        self.file_tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, padx=(5, 0), pady=5)
        scrollbar.pack(side=tk.RIGHT, fill=tk.Y, padx=(0, 5), pady=5)

        # --- TAB 2: ONLINE (ICLOUD & GOOGLE ONE NOTES) ---
        cloud_tab = ttk.Frame(notebook)
        notebook.add(cloud_tab, text="Online (iCloud & Google One)")
        self._build_cloud_tab(cloud_tab)

    def _build_cloud_tab(self, parent):
        info = ttk.Label(
            parent,
            text=(
                "• Google One Android Backups: Stored in Google's cloud and not downloadable directly as a raw local archive; "
                "export data via Google Takeout or download Google Drive items to Windows, then use 'Add Custom Folder / File...'.\n"
                "• Apple iCloud: Sign in below to list linked iCloud devices and root iCloud Drive entries."
            ),
            wraplength=1060,
            foreground="#333",
        )
        info.pack(fill=tk.X, padx=10, pady=8)

        login_frame = ttk.Frame(parent)
        login_frame.pack(fill=tk.X, padx=10, pady=5)

        ttk.Label(login_frame, text="Apple ID:").pack(side=tk.LEFT)
        self.apple_id_var = tk.StringVar()
        ttk.Entry(login_frame, textvariable=self.apple_id_var, width=30).pack(side=tk.LEFT, padx=5)

        ttk.Label(login_frame, text="Password:").pack(side=tk.LEFT)
        self.apple_pw_var = tk.StringVar()
        ttk.Entry(login_frame, textvariable=self.apple_pw_var, show="*", width=25).pack(side=tk.LEFT, padx=5)

        ttk.Button(login_frame, text="Connect to iCloud", command=self.connect_icloud).pack(side=tk.LEFT, padx=5)

        self.cloud_output = tk.Text(parent, height=25, state=tk.DISABLED, font=("Consolas", 10))
        self.cloud_output.pack(fill=tk.BOTH, expand=True, padx=10, pady=10)

    def get_default_windows_paths(self):
        user_profile = Path(os.environ.get("USERPROFILE", ""))
        app_data = Path(os.environ.get("APPDATA", ""))
        candidates = [
            ("iOS (Apple Devices / MS Store iTunes)", "ios_dir", user_profile / "Apple" / "MobileSync" / "Backup"),
            ("iOS (Classic iTunes Installer)", "ios_dir", app_data / "Apple Computer" / "MobileSync" / "Backup"),
            ("Helium Backup (User Carbon Folder)", "helium_dir", user_profile / "Carbon"),
            ("Helium Backup (Downloads Carbon)", "helium_dir", user_profile / "Downloads" / "Carbon"),
            ("ADB Backups (Downloads)", "scan_ab_dir", user_profile / "Downloads"),
            ("ADB Backups (Desktop)", "scan_ab_dir", user_profile / "Desktop"),
        ]
        return candidates

    def _inspect_ab_file(self, ab_path: Path):
        """Parse ADB backup header: magic, version, compressed_flag, cipher_mode."""
        try:
            with open(ab_path, "rb") as f:
                magic = f.readline().rstrip(b"\r\n")
                if magic != b"ANDROID BACKUP":
                    return None
                version = f.readline().decode("utf-8", errors="replace").strip()
                compressed = f.readline().decode("utf-8", errors="replace").strip() == "1"
                cipher = f.readline().decode("utf-8", errors="replace").strip()
                header_end = f.tell()
            encrypted = cipher.lower() != "none"
            return {
                "version": version,
                "compressed": compressed,
                "cipher": cipher,
                "encrypted": encrypted,
                "header_end": header_end,
            }
        except Exception:
            return None

    def _is_ios_sqlite_encrypted(self, manifest_db_path: Path) -> bool:
        if not manifest_db_path.exists():
            return False
        try:
            with open(manifest_db_path, "rb") as f:
                return f.read(16) != b"SQLite format 3\x00"
        except Exception:
            return False

    def _parse_ios_backup(self, folder_path: Path, source_label: str) -> dict:
        info_data = {}
        manifest_data = {}
        try:
            with open(folder_path / "Info.plist", "rb") as f:
                info_data = plistlib.load(f)
        except Exception:
            pass

        manifest_plist = folder_path / "Manifest.plist"
        if manifest_plist.exists():
            try:
                with open(manifest_plist, "rb") as f:
                    manifest_data = plistlib.load(f)
            except Exception:
                pass

        is_encrypted = bool(manifest_data.get("IsEncrypted", False)) or self._is_ios_sqlite_encrypted(
            folder_path / "Manifest.db"
        )
        last_date = info_data.get("Last Backup Date")
        date_str = (
            last_date.strftime("%Y-%m-%d %H:%M:%S")
            if hasattr(last_date, "strftime")
            else str(last_date or "Unknown")
        )

        return {
            "kind": "ios",
            "platform": "Apple iOS Backup",
            "name": info_data.get("Device Name", "Unknown iOS Device"),
            "version": f"iOS {info_data.get('Product Version', '?')}",
            "date": date_str,
            "encrypted": is_encrypted,
            "source": source_label,
            "target": folder_path.name,
            "path": folder_path,
        }

    def _parse_helium_dir(self, folder_path: Path, source_label: str) -> dict:
        ab_files = list(folder_path.rglob("*.ab"))
        any_encrypted = False
        for ab in ab_files:
            info = self._inspect_ab_file(ab)
            if info and info["encrypted"]:
                any_encrypted = True
                break
        return {
            "kind": "helium_dir",
            "platform": "Android Helium Backup",
            "name": folder_path.name,
            "version": f"Helium ({len(ab_files)} .ab)",
            "date": "Folder",
            "encrypted": any_encrypted,
            "source": source_label,
            "target": str(folder_path),
            "path": folder_path,
        }

    def _parse_ab_file_entry(self, ab_path: Path, source_label: str):
        meta = self._inspect_ab_file(ab_path)
        if not meta:
            return None
        return {
            "kind": "adb_file",
            "platform": "Android ADB Backup (.ab)",
            "name": ab_path.name,
            "version": f"v{meta['version']} ({meta['cipher']})",
            "date": "File",
            "encrypted": meta["encrypted"],
            "source": source_label,
            "target": str(ab_path),
            "path": ab_path,
            "ab_meta": meta,
        }

    def _parse_archive_entry(self, archive_path: Path, source_label: str) -> dict:
        ext = archive_path.suffix.lower()
        return {
            "kind": "archive_file",
            "platform": f"Archive ({ext})",
            "name": archive_path.name,
            "version": ext.lstrip(".").upper(),
            "date": "Archive",
            "encrypted": False,
            "source": source_label,
            "target": str(archive_path),
            "path": archive_path,
        }

    def scan_default_backups(self):
        self.backups.clear()
        active_dirs = []

        for source_label, kind, base_path in self.get_default_windows_paths():
            if not base_path.exists():
                continue
            active_dirs.append(str(base_path))

            if kind == "ios_dir":
                for entry in base_path.iterdir():
                    if entry.is_dir() and (entry / "Info.plist").exists():
                        self.backups.append(self._parse_ios_backup(entry, source_label))
            elif kind == "helium_dir":
                self.backups.append(self._parse_helium_dir(base_path, source_label))
            elif kind == "scan_ab_dir":
                for entry in base_path.glob("*.ab"):
                    parsed = self._parse_ab_file_entry(entry, source_label)
                    if parsed:
                        self.backups.append(parsed)

        self.path_status_var.set(
            f"Scanned {len(active_dirs)} default locations" if active_dirs else "No default backup folders found."
        )
        self._populate_backup_table()

    def add_custom_folder(self):
        folder = filedialog.askdirectory(title="Select iOS Backup, Helium Carbon Folder, or Folder Containing Backups")
        if not folder:
            return
        p = Path(folder)
        added = 0

        if (p / "Info.plist").exists():
            self.backups.append(self._parse_ios_backup(p, "Custom Folder"))
            added += 1
        elif p.name.lower() == "carbon" or any(sub.suffix.lower() == ".ab" for sub in p.rglob("*.ab")):
            self.backups.append(self._parse_helium_dir(p, "Custom Folder"))
            added += 1

        for entry in p.iterdir():
            if entry.is_dir() and (entry / "Info.plist").exists():
                self.backups.append(self._parse_ios_backup(entry, "Custom Folder"))
                added += 1
            elif entry.is_file() and entry.suffix.lower() == ".ab":
                parsed = self._parse_ab_file_entry(entry, "Custom Folder")
                if parsed:
                    self.backups.append(parsed)
                    added += 1

        if added == 0:
            messagebox.showinfo(
                "Folder Added as Generic Container",
                "No iOS Info.plist or ADB/Helium backup signature detected; listing files directly from folder.",
            )
            self.backups.append({
                "kind": "generic_dir",
                "platform": "Custom Folder",
                "name": p.name,
                "version": "Directory",
                "date": "Folder",
                "encrypted": False,
                "source": "Custom Folder",
                "target": str(p),
                "path": p,
            })

        self._populate_backup_table()

    def add_custom_file(self):
        file_path = filedialog.askopenfilename(
            title="Select ADB Backup (.ab), Archive (.zip / .tar / .tgz), or Backup File",
            filetypes=[
                ("Backup & Archive Files", "*.ab *.zip *.tar *.tgz *.tar.gz"),
                ("ADB Backup (*.ab)", "*.ab"),
                ("Archives (*.zip *.tar *.tgz)", "*.zip *.tar *.tgz"),
                ("All Files", "*.*"),
            ],
        )
        if not file_path:
            return
        p = Path(file_path)
        if p.suffix.lower() == ".ab":
            parsed = self._parse_ab_file_entry(p, "Custom File")
            if parsed:
                self.backups.append(parsed)
            else:
                messagebox.showerror("Invalid .ab File", "Missing 'ANDROID BACKUP' header.")
                return
        elif p.suffix.lower() in {".zip", ".tar", ".tgz"} or p.name.lower().endswith(".tar.gz"):
            self.backups.append(self._parse_archive_entry(p, "Custom File"))
        else:
            messagebox.showinfo("Unsupported File Type", "Select an .ab, .zip, .tar, or .tgz backup file.")
            return

        self._populate_backup_table()

    def _populate_backup_table(self):
        for item in self.backup_tree.get_children():
            self.backup_tree.delete(item)
        for idx, b in enumerate(self.backups):
            self.backup_tree.insert(
                "",
                tk.END,
                iid=str(idx),
                values=(
                    b["platform"],
                    b["name"],
                    b["version"],
                    b["date"],
                    "Yes (Locked)" if b["encrypted"] else "No",
                    b["source"],
                    b["target"],
                ),
            )

    def open_in_explorer(self):
        sel = self.backup_tree.selection()
        if not sel:
            messagebox.showinfo("Select Backup", "Please select a backup first.")
            return
        backup = self.backups[int(sel[0])]
        target = backup["path"] if backup["path"].is_dir() else backup["path"].parent
        os.startfile(str(target))

    def _prompt_password(self, title: str, prompt: str):
        while True:
            dlg = PasswordDialog(self, title=title, prompt=prompt)
            if dlg.password is None:
                return None
            if not dlg.password:
                messagebox.showwarning("Password Required", "Please enter a non-empty password.")
                continue
            return dlg.password

    def _decrypt_ab_to_tar(self, ab_path: Path, meta: dict, out_tar_path: Path) -> bool:
        """Unpack unencrypted ADB backup to TAR, or attempt AES-256 decryption if encrypted."""
        with open(ab_path, "rb") as f:
            _magic = f.readline()
            _ver = f.readline()
            _comp = f.readline()
            _cipher = f.readline()
            if not meta["encrypted"]:
                raw_payload = f.read()
            else:
                if not HAS_CRYPTO:
                    messagebox.showwarning(
                        "Missing Cryptography Library",
                        "Encrypted .ab backup detected.\nInstall 'cryptography' to attempt decryption:\n\npip install cryptography",
                    )
                    return False

                # Standard Android AB AES-256 header lines:
                # user_salt:checksum_salt:rounds:user_iv:master_key_blob
                while True:
                    pw = self._prompt_password(
                        "Encrypted ADB Backup Password",
                        f"'{ab_path.name}' uses {meta['cipher']} encryption.\nEnter the ADB backup password:",
                    )
                    if pw is None:
                        return False
                    try:
                        user_salt_hex = f.readline().decode("utf-8").strip()
                        ck_salt_hex = f.readline().decode("utf-8").strip()
                        rounds = int(f.readline().decode("utf-8").strip())
                        user_iv_hex = f.readline().decode("utf-8").strip()
                        master_blob_hex = f.readline().decode("utf-8").strip()
                        enc_payload = f.read()

                        kdf = PBKDF2HMAC(
                            algorithm=hashes.SHA1(),
                            length=32,
                            salt=bytes.fromhex(user_salt_hex),
                            iterations=rounds,
                        )
                        key = kdf.derive(pw.encode("utf-8"))
                        cipher = Cipher(algorithms.AES(key), modes.CBC(bytes.fromhex(user_iv_hex)))
                        decryptor = cipher.decryptor()
                        decrypted_blob = decryptor.update(bytes.fromhex(master_blob_hex)) + decryptor.finalize()

                        # First byte of decrypted blob is key length; next N bytes are AES key; next byte IV len
                        key_len = decrypted_blob[0]
                        master_key = decrypted_blob[1 : 1 + key_len]
                        iv_len = decrypted_blob[1 + key_len]
                        master_iv = decrypted_blob[2 + key_len : 2 + key_len + iv_len]

                        payload_cipher = Cipher(algorithms.AES(master_key), modes.CBC(master_iv))
                        p_dec = payload_cipher.decryptor()
                        padded = p_dec.update(enc_payload) + p_dec.finalize()
                        pad_len = padded[-1]
                        raw_payload = padded[:-pad_len]
                        break
                    except Exception as exc:
                        retry = messagebox.askretrycancel(
                            "Decryption Failed",
                            f"Could not decrypt '{ab_path.name}' (wrong password or format):\n{exc}",
                        )
                        if not retry:
                            return False
                        f.seek(meta["header_end"])

        tar_bytes = zlib.decompress(raw_payload) if meta["compressed"] else raw_payload
        with open(out_tar_path, "wb") as tf:
            tf.write(tar_bytes)
        return True

    def _load_tar_into_records(self, tar_path: Path, container_label: str):
        with tarfile.open(tar_path, "r:*") as tf:
            for member in tf.getmembers():
                if member.isfile():
                    parts = member.name.split("/")
                    domain = parts[1] if len(parts) > 2 and parts[0] == "apps" else parts[0]
                    self.file_records.append({
                        "domain": domain,
                        "path": member.name,
                        "meta": f"{member.size} bytes",
                        "extractor": ("tar_member", str(tar_path), member.name),
                    })

    def on_backup_selected(self, _event):
        sel = self.backup_tree.selection()
        if not sel:
            return
        backup = self.backups[int(sel[0])]

        self._cleanup_temp_session()
        self.current_backup = None
        self.file_records.clear()
        self.filter_files()

        kind = backup["kind"]

        try:
            if kind == "ios":
                manifest_db = backup["path"] / "Manifest.db"
                if backup["encrypted"]:
                    if not HAS_DECRYPT_LIB:
                        messagebox.showwarning(
                            "Missing Library",
                            "Encrypted iOS backup.\nInstall 'iphone-backup-decrypt':\n\npip install iphone-backup-decrypt",
                        )
                        return
                    self.temp_dir = tempfile.mkdtemp(prefix="ios_dec_")
                    dec_manifest = Path(self.temp_dir) / "Manifest.db"
                    while True:
                        pw = self._prompt_password(
                            "Encrypted iOS Backup Password",
                            f"Backup for '{backup['name']}' ({backup['version']}) is encrypted.\nEnter backup password:",
                        )
                        if pw is None:
                            self._cleanup_temp_session()
                            return
                        try:
                            enc = EncryptedBackup(backup_directory=str(backup["path"]), passphrase=pw)
                            enc.save_manifest_file(str(dec_manifest))
                            self.decrypted_ios_backup = enc
                            manifest_db = dec_manifest
                            break
                        except Exception as exc:
                            if not messagebox.askretrycancel("Unlock Failed", f"Wrong password or error:\n{exc}"):
                                self._cleanup_temp_session()
                                return

                if not manifest_db.exists():
                    messagebox.showerror("Missing Manifest", "Manifest.db not found.")
                    return

                conn = sqlite3.connect(str(manifest_db))
                cur = conn.cursor()
                cur.execute("SELECT fileID, domain, relativePath FROM Files WHERE flags = 1")
                for file_id, domain, rel_path in cur.fetchall():
                    self.file_records.append({
                        "domain": domain or "",
                        "path": rel_path or "",
                        "meta": file_id,
                        "extractor": ("ios_file", file_id, domain or "", rel_path or ""),
                    })
                conn.close()

            elif kind == "adb_file":
                self.temp_dir = tempfile.mkdtemp(prefix="adb_tar_")
                tar_out = Path(self.temp_dir) / "extracted.tar"
                if not self._decrypt_ab_to_tar(backup["path"], backup["ab_meta"], tar_out):
                    self._cleanup_temp_session()
                    return
                self._load_tar_into_records(tar_out, backup["name"])

            elif kind == "helium_dir":
                self.temp_dir = tempfile.mkdtemp(prefix="helium_")
                for idx, ab_file in enumerate(sorted(backup["path"].rglob("*.ab"))):
                    meta = self._inspect_ab_file(ab_file)
                    if not meta:
                        continue
                    tar_out = Path(self.temp_dir) / f"helium_{idx}.tar"
                    if self._decrypt_ab_to_tar(ab_file, meta, tar_out):
                        self._load_tar_into_records(tar_out, ab_file.parent.name)
                for other in sorted(backup["path"].rglob("*")):
                    if other.is_file() and other.suffix.lower() != ".ab":
                        rel = str(other.relative_to(backup["path"]))
                        self.file_records.append({
                            "domain": other.parent.name,
                            "path": rel,
                            "meta": f"{other.stat().st_size} bytes",
                            "extractor": ("disk_file", str(other)),
                        })

            elif kind == "archive_file":
                p = backup["path"]
                if p.suffix.lower() == ".zip":
                    with zipfile.ZipFile(p, "r") as zf:
                        for info in zf.infolist():
                            if not info.is_dir():
                                parts = info.filename.split("/")
                                self.file_records.append({
                                    "domain": parts[0] if parts else "",
                                    "path": info.filename,
                                    "meta": f"{info.file_size} bytes",
                                    "extractor": ("zip_member", str(p), info.filename),
                                })
                else:
                    self._load_tar_into_records(p, p.name)

            elif kind == "generic_dir":
                for f in sorted(backup["path"].rglob("*")):
                    if f.is_file():
                        rel = str(f.relative_to(backup["path"]))
                        self.file_records.append({
                            "domain": f.parent.name,
                            "path": rel,
                            "meta": f"{f.stat().st_size} bytes",
                            "extractor": ("disk_file", str(f)),
                        })

            self.current_backup = backup
            self.filter_files()

        except Exception as e:
            self._cleanup_temp_session()
            messagebox.showerror("Load Error", f"Failed to read backup contents:\n{e}")

    def filter_files(self):
        query = self.search_var.get().lower().strip()
        for item in self.file_tree.get_children():
            self.file_tree.delete(item)

        matched = 0
        for idx, rec in enumerate(self.file_records):
            if not query or query in rec["domain"].lower() or query in rec["path"].lower():
                self.file_tree.insert(
                    "",
                    tk.END,
                    iid=str(idx),
                    values=(rec["domain"], rec["path"], rec["meta"]),
                )
                matched += 1
                if matched >= 5000:
                    break

        total = len(self.file_records)
        note = " (showing first 5,000 — refine search)" if matched == 5000 and total > 5000 else ""
        self.file_count_var.set(f"{matched} / {total} files{note}")

    def extract_selected_file(self):
        sel = self.file_tree.selection()
        if not sel or not self.current_backup:
            messagebox.showinfo("No File Selected", "Select a file from the list first.")
            return

        rec = self.file_records[int(sel[0])]
        suggested_name = Path(rec["path"]).name or hashlib.md5(rec["path"].encode()).hexdigest()

        dest_path = filedialog.asksaveasfilename(title="Save Extracted File As", initialfile=suggested_name)
        if not dest_path:
            return

        ext_info = rec["extractor"]
        mode = ext_info[0]

        try:
            if mode == "ios_file":
                _, file_id, domain, rel_path = ext_info
                if self.current_backup["encrypted"] and self.decrypted_ios_backup:
                    self.decrypted_ios_backup.extract_file(
                        relative_path=rel_path,
                        domain=domain or None,
                        output_filename=dest_path,
                    )
                else:
                    src = self.current_backup["path"] / file_id[:2] / file_id
                    if not src.exists():
                        src = self.current_backup["path"] / file_id
                    shutil.copy2(src, dest_path)

            elif mode == "tar_member":
                _, tar_file, member_name = ext_info
                with tarfile.open(tar_file, "r:*") as tf:
                    src_f = tf.extractfile(member_name)
                    if not src_f:
                        raise FileNotFoundError(member_name)
                    with open(dest_path, "wb") as out_f:
                        shutil.copyfileobj(src_f, out_f)

            elif mode == "zip_member":
                _, zip_file, member_name = ext_info
                with zipfile.ZipFile(zip_file, "r") as zf:
                    with zf.open(member_name) as src_f, open(dest_path, "wb") as out_f:
                        shutil.copyfileobj(src_f, out_f)

            elif mode == "disk_file":
                shutil.copy2(ext_info[1], dest_path)

            messagebox.showinfo("Extracted", f"Saved to:\n{dest_path}")
        except Exception as e:
            messagebox.showerror("Extraction Failed", str(e))

    def connect_icloud(self):
        if not HAS_PYICLOUD:
            messagebox.showwarning("Missing Dependency", "Install pyicloud first:\npip install pyicloud")
            return

        apple_id = self.apple_id_var.get().strip()
        password = self.apple_pw_var.get()
        if not apple_id or not password:
            messagebox.showwarning("Credentials Required", "Enter Apple ID and password.")
            return

        def worker():
            self._log_cloud("Connecting to iCloud...")
            try:
                api = PyiCloudService(apple_id, password)
                if api.requires_2fa:
                    code_box = []
                    done_evt = threading.Event()

                    def ask_2fa():
                        c = simpledialog.askstring("Two-Factor Authentication", "Enter 6-digit Apple 2FA code:")
                        code_box.append(c)
                        done_evt.set()

                    self.after(0, ask_2fa)
                    done_evt.wait()
                    if not code_box[0] or not api.validate_2fa_code(code_box[0]):
                        self._log_cloud("2FA verification failed.")
                        return
                    if not api.is_trusted_session:
                        api.trust_session()

                self._log_cloud("\n=== Linked iCloud Devices ===")
                for dev in api.devices:
                    st = dev.status()
                    self._log_cloud(f"- {st.get('name')} ({st.get('deviceDisplayName')})")

                self._log_cloud("\n=== iCloud Drive Root ===")
                for item in api.drive.dir():
                    self._log_cloud(f"- {item}")

            except Exception as e:
                self._log_cloud(f"Error: {e}")

        threading.Thread(target=worker, daemon=True).start()

    def _log_cloud(self, text):
        def append():
            self.cloud_output.configure(state=tk.NORMAL)
            self.cloud_output.insert(tk.END, text + "\n")
            self.cloud_output.see(tk.END)
            self.cloud_output.configure(state=tk.DISABLED)

        self.after(0, append)


if __name__ == "__main__":
    app = AppleBackupExplorer()
    app.mainloop()
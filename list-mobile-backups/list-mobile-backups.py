import os
import plistlib
import shutil
import sqlite3
import tempfile
import threading
import tkinter as tk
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


class PasswordDialog(tk.Toplevel):
    """Modal password prompt with show/hide toggle."""

    def __init__(self, parent, title: str, prompt: str):
        super().__init__(parent)
        self.title(title)
        self.resizable(False, False)
        self.transient(parent)
        self.grab_set()

        self.password = None

        ttk.Label(self, text=prompt, wraplength=380).pack(padx=15, pady=(15, 8), anchor="w")

        self.pw_var = tk.StringVar()
        entry = ttk.Entry(self, textvariable=self.pw_var, show="*", width=42)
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
        self.title("Windows Apple Devices & iTunes Backup Explorer")
        self.geometry("1080x700")

        self.backups = []
        self.current_backup = None
        self.decrypted_backup = None
        self.temp_dir = None
        self.active_manifest_db = None
        self.file_records = []

        self.protocol("WM_DELETE_WINDOW", self._on_close)
        self._build_ui()
        self.scan_local_backups()

    def _cleanup_temp_session(self):
        self.decrypted_backup = None
        self.active_manifest_db = None
        if self.temp_dir and os.path.exists(self.temp_dir):
            shutil.rmtree(self.temp_dir, ignore_errors=True)
        self.temp_dir = None

    def _on_close(self):
        self._cleanup_temp_session()
        self.destroy()

    def _build_ui(self):
        notebook = ttk.Notebook(self)
        notebook.pack(fill=tk.BOTH, expand=True, padx=10, pady=10)

        # --- TAB 1: LOCAL BACKUPS ---
        local_tab = ttk.Frame(notebook)
        notebook.add(local_tab, text="Local Backups (Apple Devices / iTunes)")

        top_frame = ttk.LabelFrame(local_tab, text="Detected Storage Locations & Backups")
        top_frame.pack(fill=tk.X, padx=5, pady=5)

        btn_bar = ttk.Frame(top_frame)
        btn_bar.pack(fill=tk.X, padx=5, pady=5)

        ttk.Button(btn_bar, text="Rescan Default Paths", command=self.scan_local_backups).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_bar, text="Add Custom Backup Folder...", command=self.add_custom_folder).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_bar, text="Open Folder in Explorer", command=self.open_in_explorer).pack(side=tk.LEFT, padx=2)

        self.path_status_var = tk.StringVar(value="Scanning...")
        ttk.Label(btn_bar, textvariable=self.path_status_var, foreground="gray").pack(side=tk.RIGHT, padx=5)

        cols = ("device", "ios", "date", "encrypted", "source", "udid")
        self.backup_tree = ttk.Treeview(top_frame, columns=cols, show="headings", height=5)
        self.backup_tree.heading("device", text="Device Name")
        self.backup_tree.heading("ios", text="iOS Version")
        self.backup_tree.heading("date", text="Last Backup Date")
        self.backup_tree.heading("encrypted", text="Encrypted")
        self.backup_tree.heading("source", text="App Source")
        self.backup_tree.heading("udid", text="UDID / Folder")

        self.backup_tree.column("device", width=180)
        self.backup_tree.column("ios", width=90)
        self.backup_tree.column("date", width=155)
        self.backup_tree.column("encrypted", width=85)
        self.backup_tree.column("source", width=190)
        self.backup_tree.column("udid", width=270)
        self.backup_tree.pack(fill=tk.X, padx=5, pady=5)
        self.backup_tree.bind("<<TreeviewSelect>>", self.on_backup_selected)

        browser_frame = ttk.LabelFrame(local_tab, text="Backup Contents Browser")
        browser_frame.pack(fill=tk.BOTH, expand=True, padx=5, pady=5)

        filter_bar = ttk.Frame(browser_frame)
        filter_bar.pack(fill=tk.X, padx=5, pady=5)

        ttk.Label(filter_bar, text="Search (Domain or Path):").pack(side=tk.LEFT)
        self.search_var = tk.StringVar()
        self.search_var.trace_add("write", lambda *_: self.filter_files())
        ttk.Entry(filter_bar, textvariable=self.search_var, width=40).pack(side=tk.LEFT, padx=5)

        ttk.Button(filter_bar, text="Extract Selected File...", command=self.extract_selected_file).pack(side=tk.RIGHT, padx=2)
        self.file_count_var = tk.StringVar(value="0 files")
        ttk.Label(filter_bar, textvariable=self.file_count_var).pack(side=tk.RIGHT, padx=10)

        f_cols = ("domain", "path", "file_id")
        self.file_tree = ttk.Treeview(browser_frame, columns=f_cols, show="headings")
        self.file_tree.heading("domain", text="App / System Domain")
        self.file_tree.heading("path", text="Relative File Path")
        self.file_tree.heading("file_id", text="Hashed Storage ID")

        self.file_tree.column("domain", width=250)
        self.file_tree.column("path", width=520)
        self.file_tree.column("file_id", width=240)

        scrollbar = ttk.Scrollbar(browser_frame, orient=tk.VERTICAL, command=self.file_tree.yview)
        self.file_tree.configure(yscrollcommand=scrollbar.set)
        self.file_tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, padx=(5, 0), pady=5)
        scrollbar.pack(side=tk.RIGHT, fill=tk.Y, padx=(0, 5), pady=5)

        # --- TAB 2: ONLINE / ICLOUD ---
        cloud_tab = ttk.Frame(notebook)
        notebook.add(cloud_tab, text="Online (iCloud Devices & Drive)")
        self._build_icloud_tab(cloud_tab)

    def _build_icloud_tab(self, parent):
        info = ttk.Label(
            parent,
            text=(
                "Note: Apple does not expose raw iOS device backup archives via iCloud Web APIs, "
                "but you can sign in to view your iCloud-backed devices and browse/download iCloud Drive files."
            ),
            wraplength=980,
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

        self.icloud_output = tk.Text(parent, height=25, state=tk.DISABLED, font=("Consolas", 10))
        self.icloud_output.pack(fill=tk.BOTH, expand=True, padx=10, pady=10)

    def get_default_windows_paths(self):
        user_profile = Path(os.environ.get("USERPROFILE", ""))
        app_data = Path(os.environ.get("APPDATA", ""))
        return [
            ("Apple Devices / MS Store iTunes", user_profile / "Apple" / "MobileSync" / "Backup"),
            ("Classic iTunes Installer", app_data / "Apple Computer" / "MobileSync" / "Backup"),
        ]

    def scan_local_backups(self):
        self.backups.clear()
        found_dirs = []
        for source_label, base_path in self.get_default_windows_paths():
            if base_path.exists():
                found_dirs.append(str(base_path))
                for entry in base_path.iterdir():
                    if entry.is_dir() and (entry / "Info.plist").exists():
                        self.backups.append(self._parse_backup_metadata(entry, source_label))

        self.path_status_var.set(
            f"Active paths: {', '.join(found_dirs)}" if found_dirs else "No default backup folders found."
        )
        self._populate_backup_table()

    def add_custom_folder(self):
        folder = filedialog.askdirectory(title="Select MobileSync\\Backup or Specific UDID Backup Folder")
        if not folder:
            return
        p = Path(folder)
        if (p / "Info.plist").exists():
            self.backups.append(self._parse_backup_metadata(p, "Custom Folder"))
        else:
            for entry in p.iterdir():
                if entry.is_dir() and (entry / "Info.plist").exists():
                    self.backups.append(self._parse_backup_metadata(entry, "Custom Folder"))
        self._populate_backup_table()

    def _is_sqlite_encrypted(self, manifest_db_path: Path) -> bool:
        if not manifest_db_path.exists():
            return False
        try:
            with open(manifest_db_path, "rb") as f:
                header = f.read(16)
            return header != b"SQLite format 3\x00"
        except Exception:
            return False

    def _parse_backup_metadata(self, folder_path: Path, source_label: str) -> dict:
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

        is_encrypted = bool(manifest_data.get("IsEncrypted", False)) or self._is_sqlite_encrypted(
            folder_path / "Manifest.db"
        )

        last_date = info_data.get("Last Backup Date")
        date_str = (
            last_date.strftime("%Y-%m-%d %H:%M:%S")
            if hasattr(last_date, "strftime")
            else str(last_date or "Unknown")
        )

        return {
            "device": info_data.get("Device Name", "Unknown Device"),
            "ios": info_data.get("Product Version", "Unknown"),
            "date": date_str,
            "encrypted": is_encrypted,
            "source": source_label,
            "udid": folder_path.name,
            "path": folder_path,
        }

    def _populate_backup_table(self):
        for item in self.backup_tree.get_children():
            self.backup_tree.delete(item)
        for idx, b in enumerate(self.backups):
            self.backup_tree.insert(
                "",
                tk.END,
                iid=str(idx),
                values=(
                    b["device"],
                    b["ios"],
                    b["date"],
                    "Yes (Locked)" if b["encrypted"] else "No",
                    b["source"],
                    b["udid"],
                ),
            )

    def open_in_explorer(self):
        sel = self.backup_tree.selection()
        if not sel:
            messagebox.showinfo("Select Backup", "Please select a backup from the list first.")
            return
        backup = self.backups[int(sel[0])]
        os.startfile(str(backup["path"]))

    def _unlock_encrypted_backup(self, backup: dict) -> bool:
        if not HAS_DECRYPT_LIB:
            messagebox.showwarning(
                "Missing Library",
                "This backup is encrypted.\nInstall 'iphone-backup-decrypt' first:\n\npip install iphone-backup-decrypt",
            )
            return False

        self.temp_dir = tempfile.mkdtemp(prefix="ios_backup_")
        decrypted_manifest_path = Path(self.temp_dir) / "Manifest.db"

        while True:
            dlg = PasswordDialog(
                self,
                title="Encrypted Backup Password",
                prompt=(
                    f"Backup for '{backup['device']}' (iOS {backup['ios']}) is encrypted.\n"
                    "Enter your backup password to decrypt Manifest.db and files:"
                ),
            )
            if dlg.password is None:
                self._cleanup_temp_session()
                return False

            if not dlg.password:
                messagebox.showwarning("Password Required", "Please enter a non-empty backup password.")
                continue

            try:
                enc = EncryptedBackup(backup_directory=str(backup["path"]), passphrase=dlg.password)
                enc.save_manifest_file(str(decrypted_manifest_path))
                if not decrypted_manifest_path.exists():
                    raise RuntimeError("Failed to write decrypted Manifest.db.")
                self.decrypted_backup = enc
                self.active_manifest_db = decrypted_manifest_path
                return True
            except Exception as e:
                retry = messagebox.askretrycancel(
                    "Unlock Failed",
                    f"Could not decrypt backup (incorrect password or unsupported format):\n{e}",
                )
                if not retry:
                    self._cleanup_temp_session()
                    return False

    def on_backup_selected(self, _event):
        sel = self.backup_tree.selection()
        if not sel:
            return
        backup = self.backups[int(sel[0])]

        self._cleanup_temp_session()
        self.current_backup = None
        self.file_records.clear()
        self.filter_files()

        if backup["encrypted"]:
            if not self._unlock_encrypted_backup(backup):
                return
        else:
            manifest_db = backup["path"] / "Manifest.db"
            if not manifest_db.exists():
                messagebox.showerror("Missing Manifest", "Manifest.db not found in this backup folder.")
                return
            self.active_manifest_db = manifest_db

        try:
            conn = sqlite3.connect(str(self.active_manifest_db))
            cur = conn.cursor()
            cur.execute("SELECT fileID, domain, relativePath FROM Files WHERE flags = 1")
            for file_id, domain, rel_path in cur.fetchall():
                self.file_records.append({
                    "fileID": file_id,
                    "domain": domain or "",
                    "relativePath": rel_path or "",
                })
            conn.close()
            self.current_backup = backup
            self.filter_files()
        except Exception as e:
            self._cleanup_temp_session()
            messagebox.showerror("Manifest Error", f"Could not read Manifest.db:\n{e}")

    def filter_files(self):
        query = self.search_var.get().lower().strip()
        for item in self.file_tree.get_children():
            self.file_tree.delete(item)

        matched = 0
        for idx, rec in enumerate(self.file_records):
            if not query or query in rec["domain"].lower() or query in rec["relativePath"].lower():
                self.file_tree.insert(
                    "",
                    tk.END,
                    iid=str(idx),
                    values=(rec["domain"], rec["relativePath"], rec["fileID"]),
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
            messagebox.showinfo("No File Selected", "Select a file from the backup contents table first.")
            return

        rec = self.file_records[int(sel[0])]
        original_name = Path(rec["relativePath"]).name or rec["fileID"]

        dest_path = filedialog.asksaveasfilename(
            title="Save Extracted File As",
            initialfile=original_name,
        )
        if not dest_path:
            return

        try:
            if self.current_backup["encrypted"] and self.decrypted_backup:
                self.decrypted_backup.extract_file(
                    relative_path=rec["relativePath"],
                    domain=rec["domain"] or None,
                    output_filename=dest_path,
                )
                if not Path(dest_path).exists():
                    raise RuntimeError("Decrypted output file was not created.")
            else:
                file_id = rec["fileID"]
                src_file = self.current_backup["path"] / file_id[:2] / file_id
                if not src_file.exists():
                    src_file = self.current_backup["path"] / file_id
                if not src_file.exists():
                    raise FileNotFoundError(f"Physical backup blob missing: {src_file}")
                shutil.copy2(src_file, dest_path)

            messagebox.showinfo("Extracted", f"Successfully saved to:\n{dest_path}")
        except Exception as e:
            messagebox.showerror("Extraction Failed", str(e))

    def connect_icloud(self):
        if not HAS_PYICLOUD:
            messagebox.showwarning("Missing Dependency", "Install pyicloud first:\npip install pyicloud")
            return

        apple_id = self.apple_id_var.get().strip()
        password = self.apple_pw_var.get()
        if not apple_id or not password:
            messagebox.showwarning("Credentials Required", "Enter your Apple ID and password.")
            return

        def worker():
            self._log_icloud("Connecting to iCloud...")
            try:
                api = PyiCloudService(apple_id, password)
                if api.requires_2fa:
                    code_box = []
                    done_evt = threading.Event()

                    def ask_2fa():
                        c = simpledialog.askstring("Two-Factor Authentication", "Enter the 6-digit Apple 2FA code:")
                        code_box.append(c)
                        done_evt.set()

                    self.after(0, ask_2fa)
                    done_evt.wait()
                    if not code_box[0] or not api.validate_2fa_code(code_box[0]):
                        self._log_icloud("2FA verification failed.")
                        return
                    if not api.is_trusted_session:
                        api.trust_session()

                self._log_icloud("\n=== Linked iCloud Devices ===")
                for dev in api.devices:
                    status = dev.status()
                    self._log_icloud(
                        f"- {status.get('name')} ({status.get('deviceDisplayName')}) | Battery: {status.get('batteryLevel')}"
                    )

                self._log_icloud("\n=== iCloud Drive Root Items ===")
                for item in api.drive.dir():
                    self._log_icloud(f"- {item}")

            except Exception as e:
                self._log_icloud(f"Error: {e}")

        threading.Thread(target=worker, daemon=True).start()

    def _log_icloud(self, text):
        def append():
            self.icloud_output.configure(state=tk.NORMAL)
            self.icloud_output.insert(tk.END, text + "\n")
            self.icloud_output.see(tk.END)
            self.icloud_output.configure(state=tk.DISABLED)

        self.after(0, append)


if __name__ == "__main__":
    app = AppleBackupExplorer()
    app.mainloop()
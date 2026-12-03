import os
import plistlib
import shutil
import sqlite3
import threading
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, simpledialog, ttk

# Optional libraries for encrypted backups and iCloud access
try:
    from iOSbackup import iOSbackup
    HAS_IOSBACKUP = True
except ImportError:
    HAS_IOSBACKUP = False

try:
    from pyicloud import PyiCloudService
    HAS_PYICLOUD = True
except ImportError:
    HAS_PYICLOUD = False


class AppleBackupExplorer(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Windows Apple Devices & iTunes Backup Explorer")
        self.geometry("1050x680")

        self.backups = []
        self.current_backup = None
        self.encrypted_handler = None
        self.file_records = []  # List of dicts: {fileID, domain, relativePath, size}

        self._build_ui()
        self.scan_local_backups()

    def _build_ui(self):
        notebook = ttk.Notebook(self)
        notebook.pack(fill=tk.BOTH, expand=True, padx=10, pady=10)

        # --- TAB 1: LOCAL BACKUPS ---
        local_tab = ttk.Frame(notebook)
        notebook.add(local_tab, text="Local Backups (Apple Devices / iTunes)")

        # Top bar: Detected paths & refresh
        top_frame = ttk.LabelFrame(local_tab, text="Detected Storage Locations & Backups")
        top_frame.pack(fill=tk.X, padx=5, pady=5)

        btn_bar = ttk.Frame(top_frame)
        btn_bar.pack(fill=tk.X, padx=5, pady=5)

        ttk.Button(btn_bar, text="Rescan Default Paths", command=self.scan_local_backups).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_bar, text="Add Custom Backup Folder...", command=self.add_custom_folder).pack(side=tk.LEFT, padx=2)
        ttk.Button(btn_bar, text="Open Folder in Explorer", command=self.open_in_explorer).pack(side=tk.LEFT, padx=2)

        self.path_status_var = tk.StringVar(value="Scanning...")
        ttk.Label(btn_bar, textvariable=self.path_status_var, foreground="gray").pack(side=tk.RIGHT, padx=5)

        # Backups list table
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
        self.backup_tree.column("date", width=150)
        self.backup_tree.column("encrypted", width=80)
        self.backup_tree.column("source", width=180)
        self.backup_tree.column("udid", width=260)
        self.backup_tree.pack(fill=tk.X, padx=5, pady=5)
        self.backup_tree.bind("<<TreeviewSelect>>", self.on_backup_selected)

        # Bottom section: File browser & extraction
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

        self.file_tree.column("domain", width=240)
        self.file_tree.column("path", width=500)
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
            wraplength=950,
            foreground="#333"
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
        for item in self.backup_tree.get_children():
            self.backup_tree.delete(item)

        found_dirs = []
        for source_label, base_path in self.get_default_windows_paths():
            if base_path.exists():
                found_dirs.append(str(base_path))
                for entry in base_path.iterdir():
                    if entry.is_dir() and (entry / "Info.plist").exists():
                        meta = self._parse_backup_metadata(entry, source_label)
                        self.backups.append(meta)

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

        last_date = info_data.get("Last Backup Date")
        date_str = last_date.strftime("%Y-%m-%d %H:%M:%S") if hasattr(last_date, "strftime") else str(last_date or "Unknown")

        return {
            "device": info_data.get("Device Name", "Unknown Device"),
            "ios": info_data.get("Product Version", "Unknown"),
            "date": date_str,
            "encrypted": bool(manifest_data.get("IsEncrypted", False)),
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
                    "Yes" if b["encrypted"] else "No",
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

    def on_backup_selected(self, _event):
        sel = self.backup_tree.selection()
        if not sel:
            return
        backup = self.backups[int(sel[0])]
        self.current_backup = backup
        self.encrypted_handler = None
        self.file_records.clear()

        if backup["encrypted"]:
            if not HAS_IOSBACKUP:
                messagebox.showwarning(
                    "Encrypted Backup",
                    "This backup is encrypted. Install 'iOSbackup' (`pip install iOSbackup`) to decrypt and browse it."
                )
                return
            pw = simpledialog.askstring("Backup Password", f"Enter encryption password for {backup['device']}:", show="*")
            if not pw:
                return
            try:
                self.encrypted_handler = iOSbackup(
                    udid=backup["udid"],
                    cleartextpassword=pw,
                    backuproot=str(backup["path"].parent),
                )
                raw_files = self.encrypted_handler.getBackupFilesList()
                for f in raw_files:
                    self.file_records.append({
                        "fileID": f.get("fileID", ""),
                        "domain": f.get("domain", ""),
                        "relativePath": f.get("relativePath", ""),
                    })
            except Exception as e:
                messagebox.showerror("Decryption Error", f"Failed to unlock backup:\n{e}")
                return
        else:
            manifest_db = backup["path"] / "Manifest.db"
            if not manifest_db.exists():
                messagebox.showerror("Missing Manifest", "Manifest.db not found in this backup folder.")
                return
            try:
                conn = sqlite3.connect(str(manifest_db))
                cur = conn.cursor()
                # flags == 1 denotes actual files (2 = directories, 4 = symlinks)
                cur.execute("SELECT fileID, domain, relativePath FROM Files WHERE flags = 1")
                for file_id, domain, rel_path in cur.fetchall():
                    self.file_records.append({
                        "fileID": file_id,
                        "domain": domain,
                        "relativePath": rel_path,
                    })
                conn.close()
            except Exception as e:
                messagebox.showerror("SQLite Error", f"Could not read Manifest.db:\n{e}")
                return

        self.filter_files()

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
                if matched >= 5000:  # Cap UI rows for responsiveness; search narrows further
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
            if self.current_backup["encrypted"] and self.encrypted_handler:
                res = self.encrypted_handler.getFileDecryptedCopy(
                    relativePath=rec["relativePath"],
                    domain=rec["domain"],
                    targetFolder=str(Path(dest_path).parent),
                    targetName=Path(dest_path).name,
                )
                if not res:
                    raise RuntimeError("Decryption returned empty result.")
            else:
                file_id = rec["fileID"]
                # Modern iOS backups shard files into 2-char hex subdirectories
                src_file = self.current_backup["path"] / file_id[:2] / file_id
                if not src_file.exists():
                    # Fallback for flat backup structures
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
                    self._log_icloud(f"- {status.get('name')} ({status.get('deviceDisplayName')}) | Battery: {status.get('batteryLevel')}")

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
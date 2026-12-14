"""Tkinter front end for the Hex Format Bridge explorer.

All state and logic live in hfb.explore.Session; this module only wires
widgets to it, so the core stays testable without a display.  Open it with
`hfb gui FILE` or `python3 -m hfb gui FILE`.  Layout: a template/field tree on
the left; on the right a hex view with the selected field highlighted, and a
notebook with three panels -- Inspect (decode a selection as any value type,
edit it back), Transform (decrypt, encrypt, (de)compress a region), Verify
(checksums, hashes, signatures).
"""

from __future__ import annotations

import os
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk

from . import builtin, crypto, datatypes, digest
from .explore import Session

MAX_HEX_WINDOW = 1 << 18  # bytes rendered at once
HEX_LINE = 16


def format_value(node) -> str:
    v = node.value
    if isinstance(v, (bytes, bytearray)):
        h = bytes(v).hex()
        return h[:32] + ("..." if len(h) > 32 else "")
    return str(v)


def launch(session: Session = None, path: str = None):
    if session is None:
        if path:
            with open(path, "rb") as fh:
                session = Session(fh.read(), path)
        else:
            session = Session(b"", "")
    Explorer(session).run()


class Explorer:
    def __init__(self, session: Session):
        self.session = session
        self.root = tk.Tk()
        self.root.title("hfb explorer" + (" -- " + session.path if session.path else ""))
        self.node_map = {}       # treeview iid -> (region, node)
        self.win_start = 0       # first byte shown in the hex view
        self._build_menu()
        self._build_layout()
        self.refresh()

    def run(self):
        self.root.mainloop()

    # ---------------------------------------------------------------- layout
    def _build_menu(self):
        bar = tk.Menu(self.root)
        m = tk.Menu(bar, tearoff=0)
        m.add_command(label="Open file...", command=self.open_file)
        m.add_command(label="Save", command=self.save)
        m.add_command(label="Save as...", command=lambda: self.save(ask=True))
        m.add_separator()
        m.add_command(label="Undo", command=self.undo)
        m.add_separator()
        m.add_command(label="Exit", command=self.root.destroy)
        bar.add_cascade(label="File", menu=m)
        t = tk.Menu(bar, tearoff=0)
        t.add_command(label="Load template file...", command=self.load_template)
        builtins_menu = tk.Menu(t, tearoff=0)
        for name in sorted(self.session.templates):
            builtins_menu.add_command(label=name,
                                      command=lambda n=name: self.apply_builtin(n))
        t.add_cascade(label="Built-in templates", menu=builtins_menu)
        t.add_command(label="Apply template to selection...",
                      command=self.apply_to_selection)
        t.add_command(label="Suggest templates (magic)", command=self.suggest)
        t.add_separator()
        t.add_command(label="Re-parse all regions", command=self.refresh)
        bar.add_cascade(label="Templates", menu=t)
        self.root.config(menu=bar)

    def _build_layout(self):
        pane = ttk.PanedWindow(self.root, orient=tk.HORIZONTAL)
        pane.pack(fill=tk.BOTH, expand=True)

        left = ttk.Frame(pane)
        pane.add(left, weight=1)
        self.tree = ttk.Treeview(left, columns=("offset", "size", "type", "value"),
                                 show="tree headings", selectmode="browse")
        for col, w in (("#0", 220), ("offset", 90), ("size", 70), ("type", 80), ("value", 160)):
            self.tree.column(col, width=w, anchor="w")
            self.tree.heading(col, text=col.lstrip("#").capitalize())
        ys = ttk.Scrollbar(left, orient=tk.VERTICAL, command=self.tree.yview)
        self.tree.configure(yscrollcommand=ys.set)
        self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        ys.pack(side=tk.RIGHT, fill=tk.Y)
        self.tree.bind("<<TreeviewSelect>>", self.on_tree_select)

        right = ttk.Frame(pane)
        pane.add(right, weight=2)
        nav = ttk.Frame(right)
        nav.pack(fill=tk.X)
        ttk.Label(nav, text="Show from offset").pack(side=tk.LEFT, padx=4)
        self.go_var = tk.StringVar(value="0")
        ttk.Entry(nav, textvariable=self.go_var, width=12).pack(side=tk.LEFT)
        ttk.Button(nav, text="Go", command=self.goto).pack(side=tk.LEFT, padx=4)
        self.status_var = tk.StringVar()
        ttk.Label(nav, textvariable=self.status_var).pack(side=tk.RIGHT, padx=6)

        self.hex = tk.Text(right, font=("Courier", 10), height=16, wrap="none",
                           state=tk.DISABLED)
        hx = ttk.Scrollbar(right, orient=tk.VERTICAL, command=self.hex.yview)
        self.hex.configure(yscrollcommand=hx.set)
        self.hex.pack(fill=tk.BOTH, expand=True)
        hx.pack(side=tk.RIGHT, fill=tk.Y)
        self.hex.tag_configure("hl", background="#ffe08a")

        nb = ttk.Notebook(right)
        nb.pack(fill=tk.BOTH)
        self.nb = nb
        self._build_inspect(nb)
        self._build_transform(nb)
        self._build_verify(nb)

    # ------------------------------------------------------------ tree + hex
    def refresh(self):
        self.node_map.clear()
        self.tree.delete(*self.tree.get_children())
        for region in self.session.regions:
            rid = self.tree.insert("", "end", text=region.name,
                                   values=(f"0x{region.offset:x}", region.size,
                                           region.template, ""))
            self._insert_nodes(rid, region, region.root)
        self.render_hex()

    def _insert_nodes(self, parent, region, node, depth=0):
        if depth > 12:
            return
        for child in node.children[:500]:
            label = child.name or "(anon)"
            if child.type == "array":
                label += f" [{len(child.children)}]"
            iid = self.tree.insert(parent, "end", text=label,
                                   values=(f"0x{region.offset + child.offset:x}",
                                           child.size, child.type, format_value(child)))
            self.node_map[iid] = (region, child)
            if child.children:
                self._insert_nodes(iid, region, child, depth + 1)

    def render_hex(self):
        data = self.session.data
        start = max(0, min(self.win_start, len(data) - 1)) if data else 0
        self.win_start = start
        window = bytes(data[start:start + MAX_HEX_WINDOW])
        lines = []
        for i in range(0, len(window), HEX_LINE):
            chunk = window[i:i + HEX_LINE]
            hx = " ".join(f"{b:02x}" for b in chunk)
            asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
            lines.append(f"{start + i:08x}  {hx:<{HEX_LINE * 3 - 1}}  |{asc}|")
        self.hex.config(state=tk.NORMAL)
        self.hex.delete("1.0", "end")
        self.hex.insert("1.0", "\n".join(lines))
        self.hex.config(state=tk.DISABLED)
        self.status_var.set(f"{len(data)} bytes, "
                            f"{len(self.session.templates)} templates, "
                            f"{len(self.session.regions)} regions")

    def goto(self):
        try:
            self.win_start = int(self.go_var.get().replace("0x", ""), 16) \
                if self.go_var.get().startswith("0x") else int(self.go_var.get())
        except ValueError:
            return
        self.render_hex()

    def _hex_index(self, off):
        """Text-widget index of byte `off` in the hex view, or None."""
        rel = off - self.win_start
        if rel < 0 or rel >= MAX_HEX_WINDOW:
            return None
        line = rel // HEX_LINE + 1
        col = rel % HEX_LINE
        return f"{line}.{10 + col * 3}", f"{line}.{12 + col * 3}"

    def highlight(self, off, size):
        self.hex.tag_remove("hl", "1.0", "end")
        for i in range(min(size, 4096)):
            span = self._hex_index(off + i)
            if span:
                self.hex.tag_add("hl", span[0], span[1])

    def on_tree_select(self, _event=None):
        iid = self.tree.focus()
        entry = self.node_map.get(iid)
        if not entry:
            return
        region, node = entry
        self.highlight(region.offset + node.offset, max(node.size, 1))
        enum = self.session.enum_name(region, node)
        self.status_var.set(f"{node.name or '(anon)'}: {node.type}"
                            + (f" = {enum} ({node.value})" if enum
                               else f" = {format_value(node)}"))

    def selected_node(self):
        entry = self.node_map.get(self.tree.focus())
        return entry

    # --------------------------------------------------------------- actions
    def open_file(self):
        path = filedialog.askopenfilename()
        if not path:
            return
        with open(path, "rb") as fh:
            self.session = Session(fh.read(), path)
        self.root.title("hfb explorer -- " + path)
        self.refresh()

    def save(self, ask=False):
        path = self.session.path
        if ask or not path:
            path = filedialog.asksaveasfilename()
            if not path:
                return
        try:
            self.session.save(path)
        except Exception as e:
            messagebox.showerror("hfb", str(e))

    def undo(self):
        edit = self.session.undo()
        if edit:
            self.render_hex()
            self.refresh()

    def load_template(self):
        path = filedialog.askopenfilename()
        if not path:
            return
        lang = simpledialog.askstring("hfb", "Dialect (kaitai, bt, hexpat, ...)",
                                      initialvalue="kaitai")
        try:
            sch = self.session.add_template_file(path, lang)
            messagebox.showinfo("hfb", f"loaded {sch.id}: {len(sch.types)} type(s)")
        except Exception as e:
            messagebox.showerror("hfb", f"parse failed: {e}")

    def _report_parse_errors(self, region):
        """A tolerant parse still succeeds; surface what failed, where, so
        the template can be fixed while the partial tree stays on screen."""
        if not region.errors:
            return
        shown = "\n".join(region.errors[:8])
        more = (f"\n... and {len(region.errors) - 8} more"
                if len(region.errors) > 8 else "")
        messagebox.showwarning(
            "hfb -- incomplete parse",
            f"{len(region.errors)} field(s) failed; each one is an 'error' "
            f"node in the tree:\n{shown}{more}")

    def apply_builtin(self, name):
        try:
            region = self.session.parse(name, 0)
        except Exception as e:
            messagebox.showerror("hfb", f"parse failed: {e}")
            return
        self.refresh()
        self._report_parse_errors(region)

    def apply_to_selection(self):
        names = sorted(self.session.templates)
        name = simpledialog.askstring("hfb", "Template to apply:\n" + ", ".join(names[:20]),
                                      initialvalue=names[0] if names else None)
        if not name or name not in self.session.templates:
            return
        entry = self.selected_node()
        if entry:
            region, node = entry
            off, size = region.offset + node.offset, node.size
        else:
            off = self.win_start
            size = len(self.session.data) - off
        if size <= 0:
            messagebox.showerror("hfb", "empty selection")
            return
        try:
            region = self.session.parse(name, off, size)
        except Exception as e:
            messagebox.showerror("hfb", f"parse failed: {e}")
            return
        self.refresh()
        self._report_parse_errors(region)

    def suggest(self):
        hits = self.session.guess_templates()
        if hits:
            self.apply_builtin(hits[0])
        else:
            messagebox.showinfo("hfb", "no magic number matched a built-in template")

    # --------------------------------------------------------- inspect panel
    def _build_inspect(self, nb):
        f = ttk.Frame(nb)
        nb.add(f, text="Inspect")
        ttk.Label(f, text="Type").grid(row=0, column=0, sticky="w", padx=4)
        self.spec_var = tk.StringVar(value="u32le")
        ttk.Combobox(f, textvariable=self.spec_var, values=datatypes.catalog(),
                     width=16).grid(row=0, column=1, sticky="w")
        ttk.Button(f, text="Decode selection", command=self.decode_selection)\
            .grid(row=0, column=2, padx=4)
        self.decoded_var = tk.StringVar()
        ttk.Label(f, textvariable=self.decoded_var, width=48).grid(row=1, column=0,
                                                                   columnspan=3, sticky="w", padx=4)
        ttk.Label(f, text="New value").grid(row=2, column=0, sticky="w", padx=4)
        self.new_val = tk.StringVar()
        ttk.Entry(f, textvariable=self.new_val, width=32).grid(row=2, column=1, sticky="w")
        ttk.Button(f, text="Encode + patch", command=self.encode_patch)\
            .grid(row=2, column=2, padx=4)
        self.endian_var = tk.StringVar(value="(node)")
        ttk.Combobox(f, textvariable=self.endian_var, values=["(node)", "le", "be"],
                     width=8).grid(row=2, column=3)
        f.columnconfigure(1, weight=1)

    def _selection(self):
        """(offset, size) of the current selection: the tree node if one is
        picked, else the hex window start with everything to EOF."""
        entry = self.selected_node()
        if entry:
            region, node = entry
            return region.offset + node.offset, node.size
        return self.win_start, len(self.session.data) - self.win_start

    def decode_selection(self):
        off, size = self._selection()
        if size <= 0:
            self.decoded_var.set("empty selection")
            return
        spec = self.spec_var.get()
        try:
            raw = self.session.selection_slice(off, min(size, 64))
            v = datatypes.decode_bytes(spec, raw)
            extra = ""
            if spec in datatypes.TIMESTAMP_FORMATS and spec != "iso8601":
                from datetime import datetime
                extra = f"  ({v.isoformat() if isinstance(v, datetime) else v})"
            self.decoded_var.set(f"0x{off:x} [{spec}] = {v}{extra}")
        except Exception as e:
            self.decoded_var.set(f"error: {e}")

    def encode_patch(self):
        off, size = self._selection()
        spec = self.spec_var.get()
        endian = self.endian_var.get()
        try:
            raw = datatypes.encode_text(spec, self.new_val.get(),
                                        size=size if size > 0 else None)
            if size > 0 and len(raw) != size:
                raise ValueError(f"encoded {len(raw)} bytes, selection holds {size}")
            note = f"{spec} = {self.new_val.get()}"
            self.session.patch(off, raw, note)
            self.render_hex()
            self.refresh()
        except Exception as e:
            messagebox.showerror("hfb", str(e))

    # ------------------------------------------------------- transform panel
    def _build_transform(self, nb):
        f = ttk.Frame(nb)
        nb.add(f, text="Transform")
        ttk.Label(f, text="Algorithm").grid(row=0, column=0, sticky="w", padx=4)
        self.alg_var = tk.StringVar(value="aes-128-cbc")
        ttk.Combobox(f, textvariable=self.alg_var, values=crypto.ALGORITHMS,
                     width=16).grid(row=0, column=1, sticky="w")
        ttk.Label(f, text="ciphers via pycryptodome; rc4/xor are for legacy formats only")\
            .grid(row=0, column=2, columnspan=2, sticky="w")
        ttk.Label(f, text="Key").grid(row=1, column=0, sticky="w", padx=4)
        self.key_var = tk.StringVar()
        ttk.Entry(f, textvariable=self.key_var, width=44).grid(row=1, column=1, sticky="w")
        ttk.Label(f, text="hex:/text:/b64:/pass:").grid(row=1, column=2, sticky="w")
        ttk.Label(f, text="IV / nonce").grid(row=2, column=0, sticky="w", padx=4)
        self.iv_var = tk.StringVar()
        ttk.Entry(f, textvariable=self.iv_var, width=44).grid(row=2, column=1, sticky="w")
        ttk.Label(f, text="Region").grid(row=3, column=0, sticky="w", padx=4)
        self.range_var = tk.StringVar()
        ttk.Label(f, textvariable=self.range_var).grid(row=3, column=1, sticky="w")
        ttk.Button(f, text="Use node / window", command=self._set_range).grid(row=3, column=2)
        self.tr_off, self.tr_size = 0, 0
        ttk.Button(f, text="Decrypt -> buffer", command=lambda: self.run_transform(True))\
            .grid(row=4, column=0, padx=4, pady=4, sticky="w")
        ttk.Button(f, text="Decrypt + patch file", command=lambda: self.run_transform(True, True))\
            .grid(row=4, column=1, pady=4, sticky="w")
        ttk.Button(f, text="Encrypt -> buffer", command=lambda: self.run_transform(False))\
            .grid(row=4, column=2, pady=4, sticky="w")
        ttk.Label(f, text="Compress").grid(row=5, column=0, sticky="w", padx=4)
        self.comp_var = tk.StringVar(value="zlib")
        ttk.Combobox(f, textvariable=self.comp_var,
                     values=["zlib", "gzip", "deflate", "bz2", "lzma"],
                     width=10).grid(row=5, column=1, sticky="w")
        ttk.Button(f, text="Decompress -> buffer",
                   command=lambda: self.run_comp(True)).grid(row=5, column=2)
        ttk.Button(f, text="Compress -> buffer",
                   command=lambda: self.run_comp(False)).grid(row=5, column=3)
        self.buffer_view = None
        self.buffer_data = b""
        f.columnconfigure(1, weight=1)

    def _set_range(self):
        off, size = self._selection()
        self.tr_off, self.tr_size = off, size
        self.range_var.set(f"0x{off:x} + {size} bytes")

    def run_transform(self, decrypt, patch=False):
        if self.tr_size <= 0:
            self._set_range()
        try:
            data = self.session.selection_slice(self.tr_off, self.tr_size)
            spec = {"algorithm": self.alg_var.get(), "key": self.key_var.get(),
                    "iv": self.iv_var.get() or None, "decrypt": decrypt}
            out = self.session.decrypt(data, spec)
            if patch:
                self.session.patch(self.tr_off, out, f"{self.alg_var.get()}")
                self.render_hex()
                self.refresh()
            else:
                self.show_buffer(out)
        except Exception as e:
            messagebox.showerror("hfb", str(e))

    def run_comp(self, decompress):
        if self.tr_size <= 0:
            self._set_range()
        try:
            data = self.session.selection_slice(self.tr_off, self.tr_size)
            s = self.session
            out = s.decompress(data, self.comp_var.get()) if decompress \
                else s.compress(data, self.comp_var.get())
            self.show_buffer(out)
        except Exception as e:
            messagebox.showerror("hfb", str(e))

    def show_buffer(self, data: bytes):
        self.buffer_data = data
        if self.buffer_view is None or not self.buffer_view.winfo_exists():
            self.buffer_view = tk.Toplevel(self.root)
            self.buffer_view.title("buffer")
            txt = tk.Text(self.buffer_view, font=("Courier", 10), width=100, height=24)
            txt.pack(fill=tk.BOTH, expand=True)
            self.buffer_text = txt
            ttk.Button(self.buffer_view, text="Apply template to buffer...",
                       command=self.parse_buffer).pack(fill=tk.X)
        self.buffer_text.delete("1.0", "end")
        try:
            text = data.decode("utf-8")
            self.buffer_text.insert("1.0", text[:100000])
        except UnicodeDecodeError:
            self.buffer_text.insert("1.0", data[:20000].hex())

    def parse_buffer(self):
        """Re-parse the transformed buffer with a template, as a new region
        over the same file bytes is not possible, so offer a preview only."""
        names = sorted(self.session.templates)
        name = simpledialog.askstring("hfb", "Template:\n" + ", ".join(names[:20]),
                                      initialvalue=names[0] if names else None)
        if not name:
            return
        try:
            sub = Session(self.buffer_data, "")
            sub.templates = {k: v for k, v in self.session.templates.items()}
            region = sub.parse(name, 0)
            lines = []
            for path, node in region.root.flat():
                v = format_value(node) if not node.children else ""
                lines.append(f"{path}  {node.type} = {v}")
            for msg in region.errors:
                lines.append(f"!! {msg}")
            self.buffer_text.delete("1.0", "end")
            self.buffer_text.insert("1.0", "\n".join(lines[:5000]))
        except Exception as e:
            messagebox.showerror("hfb", str(e))

    # ---------------------------------------------------------- verify panel
    def _build_verify(self, nb):
        f = ttk.Frame(nb)
        nb.add(f, text="Verify")
        ttk.Label(f, text="Algorithm").grid(row=0, column=0, sticky="w", padx=4)
        self.vf_var = tk.StringVar(value="crc32")
        ttk.Combobox(f, textvariable=self.vf_var, values=digest.ALL_ALGOS,
                     width=20).grid(row=0, column=1, sticky="w")
        ttk.Label(f, text="Expected").grid(row=1, column=0, sticky="w", padx=4)
        self.exp_var = tk.StringVar()
        ttk.Entry(f, textvariable=self.exp_var, width=40).grid(row=1, column=1, sticky="w")
        ttk.Button(f, text="Take from node", command=self.expected_from_node)\
            .grid(row=1, column=2)
        ttk.Label(f, text="Over").grid(row=2, column=0, sticky="w", padx=4)
        self.cover_var = tk.StringVar(value="whole file")
        ttk.Combobox(f, textvariable=self.cover_var,
                     values=["whole file", "parent field bytes", "explicit range"],
                     width=22).grid(row=2, column=1, sticky="w")
        self.cov_off, self.cov_size = tk.StringVar(), tk.StringVar()
        ttk.Entry(f, textvariable=self.cov_off, width=12).grid(row=2, column=2)
        ttk.Entry(f, textvariable=self.cov_size, width=12).grid(row=2, column=3)
        ttk.Button(f, text="Verify", command=self.run_verify).grid(row=3, column=0, padx=4, pady=4)
        self.verify_var = tk.StringVar()
        ttk.Label(f, textvariable=self.verify_var, width=60).grid(row=3, column=1,
                                                                  columnspan=3, sticky="w")
        f.columnconfigure(1, weight=1)

    def expected_from_node(self):
        entry = self.selected_node()
        if entry:
            _, node = entry
            v = node.value
            self.exp_var.set(str(v) if isinstance(v, int) else
                             (bytes(v).hex() if isinstance(v, (bytes, bytearray)) else str(v)))

    def _coverage(self):
        entry = self.selected_node()
        mode = self.cover_var.get()
        if mode == "explicit range":
            off = int(self.cov_off.get().replace("0x", ""), 16) \
                if self.cov_off.get().startswith("0x") else int(self.cov_off.get())
            return off, int(self.cov_size.get())
        if mode == "parent field bytes" and entry:
            region, node = entry
            if node.offset:
                return region.offset, node.offset  # everything before the field
        return 0, len(self.session.data)

    def run_verify(self):
        try:
            off, size = self._coverage()
            data = self.session.selection_slice(off, size)
            got, ok = self.session.verify(data, self.vf_var.get(), self.exp_var.get())
            self.verify_var.set(f"computed {got} -- {'MATCH' if ok else 'MISMATCH'}")
        except Exception as e:
            self.verify_var.set(f"error: {e}")

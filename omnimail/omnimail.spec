# omnimail.spec
from PyInstaller.utils.hooks import collect_all

datas, binaries, hiddenimports = [], [], []
for pkg in ("certifi", "cryptography", "msal", "gnupg", "keyring", "prompt_toolkit", "imapclient", "jmap_engine", "pythonbird"):
    d, b, h = collect_all(pkg)
    datas += d
    binaries += b
    hiddenimports += h

a = Analysis(
    ["src/omnimail/cli.py"],
    pathex=["src"],
    binaries=binaries,
    datas=datas,
    hiddenimports=hiddenimports + ["keyring.backends.Windows"],
    noarchive=False,
)
pyz = PYZ(a.pure)
exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.datas,
    [],
    name="omnimail",
    debug=False,
    strip=False,
    upx=True,
    console=True,
)

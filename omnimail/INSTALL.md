python -m venv .venv
# Windows (PowerShell / cmd):
.venv\Scripts\Activate.ps1
# Linux / macOS:
source .venv/bin/activate

pip install --upgrade pip
pip install -e .

pip install pyinstaller
pyinstaller --clean omnimail.spec


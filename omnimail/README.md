# 1. Install package and PyInstaller
pip install . pyinstaller

# 2. Compile into dist/omnimail.exe
pyinstaller omnimail.spec

# 3. Example invocations
omnimail.exe fetch --protocol imap4 --host imap.gmail.com -u user@gmail.com --auth-method oauth2_browser --interactive browser
omnimail.exe fetch --protocol imap4 --host outlook.office365.com -u user@corp.com --auth-method push_number --client-id <APP_ID>
omnimail.exe tb-apply --host imap.example.com -u user@example.com --folder INBOX --recursive
omnimail.exe sieve-server --mode background --backend-host imap.example.com --smtp-host smtp.example.com -u user@example.com

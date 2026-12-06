# Prompt interactively for protocol, security mode, host, port, username, and auth
omnimail.exe fetch

# Launch interactive REPL
omnimail.exe repl

# Launch REPL with --bundled-impl and starttls
omnimail.exe --bundled-impl repl --security starttls

# Fetch IMAP4 messages over TLS with OAuth2 browser login
omnimail.exe fetch --protocol imap4 --host imap.gmail.com --security tls -u user@gmail.com --auth-method oauth2_browser --interactive browser

# Send an SMTP message with GPG signing/encryption over STARTTLS
omnimail.exe send --host smtp.example.com --port 587 --security starttls -u user@example.com --to peer@example.com --subject "Status" --body "Hello" --gpg-encrypt --gpg-sign user@example.com

# Recursively apply Thunderbird filter rules & address book checks to IMAP folders
omnimail.exe tb-apply --host imap.example.com --security tls -u user@example.com --folder INBOX --recursive

# Run virtual ManageSieve server in the background
omnimail.exe sieve-server --mode background --listen-host 127.0.0.1 --listen-port 4190 --backend-protocol imap4 --backend-host imap.example.com --security tls -u user@example.com


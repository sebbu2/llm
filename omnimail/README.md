# Interactive prompts during connection (uses external modules by default)
omnimail.exe fetch

# Interactive REPL mode
omnimail.exe repl

# Force built-in implementations across CLI or REPL
omnimail.exe --bundled-impl repl
omnimail.exe --bundled-impl fetch --protocol imap4 --host imap.example.com -u user@example.com

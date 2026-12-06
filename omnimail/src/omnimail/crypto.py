import os
import shutil
from email import policy
from email.message import EmailMessage
from email.parser import BytesParser
from typing import Optional
import click
import gnupg
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.serialization import pkcs7


class CryptoEngine:
    def __init__(self, gnupg_home: Optional[str] = None, gpg_passphrase: Optional[str] = None):
        self.gnupg_home = gnupg_home or os.path.expanduser("~/.gnupg")
        if os.name == "nt" and not gnupg_home:
            win_gpg = os.path.join(os.environ.get("APPDATA", ""), "gnupg")
            if os.path.exists(win_gpg):
                self.gnupg_home = win_gpg

        gpg_bin = shutil.which("gpg") or shutil.which("gpg2") or "gpg"
        self.gpg = gnupg.GPG(gpgbinary=gpg_bin, gnupghome=self.gnupg_home, use_agent=True)
        self.gpg_passphrase = gpg_passphrase

    def _ensure_gpg_passphrase(self, key_hint: str = "") -> str:
        if not self.gpg_passphrase:
            self.gpg_passphrase = click.prompt(
                f"Enter GPG master password / passphrase {f'({key_hint})' if key_hint else ''}",
                hide_input=True,
            )
        return self.gpg_passphrase

    def list_gpg_keys(self, secret: bool = False) -> list[dict]:
        return self.gpg.list_keys(secret=secret)

    def unlock_gpg_keyring(self, key_id: Optional[str] = None) -> bool:
        """Tests unlocking a secret key in the local keyring via loopback pinentry."""
        secret_keys = self.list_gpg_keys(secret=True)
        if not secret_keys:
            raise RuntimeError(f"No secret keys found in {self.gnupg_home}")
        target = key_id or secret_keys[0]["fingerprint"]
        pw = self._ensure_gpg_passphrase(target[-16:])
        test_sig = self.gpg.sign("unlock-probe", keyid=target, passphrase=pw)
        if not test_sig.data:
            self.gpg_passphrase = None
            raise PermissionError(f"Failed to unlock GPG key {target}: {test_sig.stderr}")
        return True

    def gpg_encrypt_sign(self, plaintext: str, recipients: list[str], signer: Optional[str] = None) -> str:
        pw = self._ensure_gpg_passphrase(signer or "") if signer else None
        encrypted = self.gpg.encrypt(
            plaintext,
            recipients=recipients,
            sign=signer,
            passphrase=pw,
            always_trust=True,
        )
        if not encrypted.ok:
            raise RuntimeError(f"GPG encryption failed: {encrypted.stderr}")
        return str(encrypted)

    def gpg_decrypt(self, ciphertext: str) -> str:
        decrypted = self.gpg.decrypt(ciphertext)
        if not decrypted.ok:
            pw = self._ensure_gpg_passphrase()
            decrypted = self.gpg.decrypt(ciphertext, passphrase=pw)
        if not decrypted.ok:
            raise RuntimeError(f"GPG decryption failed: {decrypted.stderr}")
        return str(decrypted)

    # --- S/MIME Operations ---

    @staticmethod
    def smime_sign(msg: EmailMessage, cert_pem_path: str, key_pem_path: str, key_password: Optional[bytes] = None) -> bytes:
        with open(cert_pem_path, "rb") as f:
            cert = x509.load_pem_x509_certificate(f.read())
        with open(key_pem_path, "rb") as f:
            key = serialization.load_pem_private_key(f.read(), password=key_password)

        raw_payload = msg.as_bytes(policy=policy.SMTP)
        options = [pkcs7.PKCS7Options.DetachedSignature]
        return (
            pkcs7.PKCS7SignatureBuilder()
            .set_data(raw_payload)
            .add_signer(cert, key, hashes.SHA256())
            .sign(serialization.Encoding.SMIME, options)
        )

    @staticmethod
    def smime_encrypt(msg: EmailMessage, recipient_cert_paths: list[str]) -> bytes:
        certs = []
        for path in recipient_cert_paths:
            with open(path, "rb") as f:
                certs.append(x509.load_pem_x509_certificate(f.read()))

        builder = pkcs7.PKCS7EnvelopeBuilder().set_data(msg.as_bytes(policy=policy.SMTP))
        for cert in certs:
            builder = builder.add_recipient(cert)
        return builder.encrypt(serialization.Encoding.SMIME, [])

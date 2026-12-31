import base64, hashlib, json
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

NAME = b"AGGL Platform WS 1"
PLATFORM_KEY = base64.b64decode("br9rKCGqARluheQ2joPg3MZc/o+CzLpvj60NVSBn1RU=")


class Secure:
    """Encrypts an open WebSocket. Any error means: close it and connect again."""

    def __init__(self, socket):
        self.socket = socket
        self.sent = self.received = 0
        once = X25519PrivateKey.generate()
        own = once.public_key().public_bytes_raw()
        socket.send(b"\x01" + own)
        theirs = socket.recv(timeout=10)
        mix = lambda key: once.exchange(X25519PublicKey.from_public_bytes(key))
        salt = hashlib.sha256(NAME + PLATFORM_KEY + own + theirs).digest()
        keys = HKDF(hashes.SHA256(), 64, salt, NAME).derive(mix(theirs) + mix(PLATFORM_KEY))
        self.out_key, self.in_key = AESGCM(keys[:32]), AESGCM(keys[32:])
        if self.recv(timeout=10)["type"] != "ready":
            raise ValueError("This is not Platform")

    def send(self, message):
        # The first byte says what is inside: 0 for JSON, 1 for a photo or a frame.
        if isinstance(message, bytes):
            body = b"\x01" + message
        else:
            body = b"\x00" + json.dumps(message).encode()
        self.socket.send(self.out_key.encrypt(self.sent.to_bytes(12, "big"), body, None))
        self.sent += 1

    def recv(self, timeout=None):
        data = self.socket.recv(timeout=timeout)
        body = self.in_key.decrypt(self.received.to_bytes(12, "big"), data, None)
        self.received += 1
        return json.loads(body[1:])

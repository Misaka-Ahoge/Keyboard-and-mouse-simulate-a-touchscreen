"""Read the public-key fingerprint from the bundled desktop receiver."""
import hashlib
import sys
from cryptography.hazmat.primitives import serialization

sys.path.insert(0, sys.argv[1])
from receiver import receiver_key

public_key = receiver_key().public_key().public_bytes(
    serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
print(hashlib.sha256(public_key).hexdigest())

"""Cihazin gizli anahtarini duz HTTP uzerinden sifreli kaydi (ESP srvlink.c build_enroll).

Sunucunun P-256 ozel anahtari ilk acilista uretilir ve yalniz data/enroll_priv.pem'dedir;
acik yarisi ESP yazilimina gomulur (enroll_pub.h). Dosya kaybolursa kayitli cihazlar
etkilenmez, yeni cihazlar icin ESP'nin yeni acik anahtarla derlenmesi gerekir.
"""
import hashlib
import hmac
import os
import re

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec

from .db import data_dir

_priv = None


def load():
    global _priv
    path = os.path.join(data_dir(), 'enroll_priv.pem')
    if not os.path.exists(path):
        pem = ec.generate_private_key(ec.SECP256R1()).private_bytes(
            serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())
        tmp = path + '.yeni'
        with open(os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'wb') as f:
            f.write(pem)
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    with open(path, 'rb') as f:
        _priv = serialization.load_pem_private_key(f.read(), None)


def pub_hex() -> str:
    return _priv.public_key().public_bytes(serialization.Encoding.X962,
                                           serialization.PublicFormat.UncompressedPoint).hex()


def open_key(dev_id: str, j: dict) -> str | None:
    """{"epk","ct","mac"} -> cihaz anahtari (hex); bozuksa None."""
    epk, ct, mac = (str(j.get(k, '')).lower() for k in ('epk', 'ct', 'mac'))
    if not re.fullmatch('04[0-9a-f]{128}', epk) or not all(re.fullmatch('[0-9a-f]{64}', x) for x in (ct, mac)):
        return None
    e, c = bytes.fromhex(epk), bytes.fromhex(ct)
    try:
        z = _priv.exchange(ec.ECDH(), ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), e))
    except ValueError:                # nokta egri uzerinde degil
        return None
    want = hmac.new(z, b'trusens-enroll-mac' + dev_id.encode() + e + c, hashlib.sha256).digest()
    if not hmac.compare_digest(want, bytes.fromhex(mac)):
        return None
    pad = hmac.new(z, b'trusens-enroll-key' + e, hashlib.sha256).digest()
    return bytes(a ^ b for a, b in zip(c, pad)).hex()

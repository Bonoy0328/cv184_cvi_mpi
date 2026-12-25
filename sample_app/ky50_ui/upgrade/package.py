#!/usr/bin/env python3
"""Offline KY50 package builder. Never copy signing keys into the target tree."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import zipfile
from cryptography.hazmat.primitives import serialization as ser
from cryptography.hazmat.backends import default_backend
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

BOARD = b'KY50-CV1842HP-K13-K15-NAND-v1'
HEADER = struct.Struct('<32sIIII32s32s')
ABI = 1
PEB = 131072


def create_key(path):
    key = Ed25519PrivateKey.generate()
    pem = key.private_bytes(ser.Encoding.PEM, ser.PrivateFormat.PKCS8, ser.NoEncryption())
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as f:
        f.write(pem)


def load_key(path):
    if path.stat().st_mode & 0o077:
        raise ValueError('Signing key must be private (0600)')
    key = ser.load_pem_private_key(path.read_bytes(), password=None, backend=default_backend())
    if not isinstance(key, Ed25519PrivateKey):
        raise ValueError('Expected an Ed25519 private key')
    return key


def public_key(key):
    return key.public_key().public_bytes(ser.Encoding.Raw, ser.PublicFormat.Raw)


def digest(data):
    return hashlib.sha256(data).digest()


def encode(version, boot, rootfs, key):
    if not 0 < version <= 4294967295:
        raise ValueError('Version must be an increasing positive 32-bit integer')
    if not 4096 <= len(boot) <= 7 * 1024**2 or boot[:4] != b'\xd0\x0d\xfe\xed':
        raise ValueError('Expected a raw FIT')
    if not 3 * PEB <= len(rootfs) <= 64 * 1024**2 or len(rootfs) % PEB:
        raise ValueError('Invalid UBI size')
    for off in range(0, len(rootfs), PEB):
        if rootfs[off:off+4] != b'UBI#' or rootfs[off+2048:off+2052] != b'UBI!':
            raise ValueError('Expected a raw 2K/128K UBI image')
    header = HEADER.pack(BOARD, ABI, version, len(boot), len(rootfs), digest(boot), digest(rootfs))
    return header + key.sign(header) + boot + rootfs


def write_zip(path, body):
    # Only this canonical single-entry container is accepted. No extraction.
    item = zipfile.ZipInfo('ky50.bin')
    item.create_system = 3
    item.external_attr = 0o100644 << 16
    with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_STORED) as z:
        z.writestr(item, body)
    with zipfile.ZipFile(path) as z:
        if z.read('ky50.bin') != body:
            raise ValueError('Zip readback failed')


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--new-key', required=True, type=Path)
    create_key(ap.parse_args().new_key)

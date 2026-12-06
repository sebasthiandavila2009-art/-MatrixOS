#!/usr/bin/env python3
"""
Builds assets/roots.bin: the root certificates MatrixOS trusts for https,
from Mozilla's list (the Python 'certifi' package). Only what checking needs
is kept: each root's name (subject, DER) and public key (SubjectPublicKeyInfo).

  MXCA  u32 count
  then per root: u16 subject length, subject, u16 key length, key, u8 label length, label
"""
import struct, sys, certifi, warnings
from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa, ec

warnings.simplefilter('ignore')
certs = x509.load_pem_x509_certificates(open(certifi.where(), 'rb').read())
out = b''
count = 0
for c in certs:
    key = c.public_key()
    if isinstance(key, ec.EllipticCurvePublicKey) and key.curve.name not in ('secp256r1', 'secp384r1'):
        continue                    # P-521: not supported
    if not isinstance(key, (rsa.RSAPublicKey, ec.EllipticCurvePublicKey)):
        continue
    subject = c.subject.public_bytes()
    spki = key.public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    names = c.subject.get_attributes_for_oid(x509.NameOID.COMMON_NAME) or \
            c.subject.get_attributes_for_oid(x509.NameOID.ORGANIZATION_NAME)
    label = (names[0].value if names else 'Root').encode('ascii', 'replace')[:63]
    out += struct.pack('<H', len(subject)) + subject + struct.pack('<H', len(spki)) + spki
    out += bytes([len(label)]) + label
    count += 1

data = b'MXCA' + struct.pack('<I', count) + out
open(sys.argv[1] if len(sys.argv) > 1 else 'assets/roots.bin', 'wb').write(data)
print('%d roots, %d bytes' % (count, len(data)))

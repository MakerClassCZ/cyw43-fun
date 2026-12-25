"""Makes roots.h, the roots of the web that the example trusts: python roots.py. Needs certifi and cryptography."""
import hashlib
from pathlib import Path
import certifi
from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.x509.oid import NameOID

WANTED = ["ISRG Root X1", "ISRG Root X2", "GTS Root R1", "GTS Root R4", "DigiCert Global Root G2",
          "DigiCert Global Root CA", "Sectigo Public Server Authentication Root R46",
          "Sectigo Public Server Authentication Root E46", "USERTrust RSA Certification Authority",
          "USERTrust ECC Certification Authority"]


def numbers(data):
    return "\n".join("    " + "".join("0x%02x, " % b for b in data[i:i + 16]).rstrip() for i in range(0, len(data), 16))


found = {}
for c in x509.load_pem_x509_certificates(Path(certifi.where()).read_bytes()):
    for name in c.subject.get_attributes_for_oid(NameOID.COMMON_NAME):
        found[name.value] = c
keys, table = "", ""
for i, name in enumerate(WANTED):
    key = found[name].public_key().public_bytes(serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
    keys += "static const uint8_t root_%d[] = {  // %s\n%s\n};\n" % (i, name, numbers(key))
    digest = hashlib.sha256(found[name].subject.public_bytes()).digest()
    table += "    {{\n%s\n    }, sizeof root_%d, root_%d},\n" % (numbers(digest), i, i)
Path(__file__).with_name("roots.h").write_text("""// Made by roots.py from the list of Mozilla in certifi %s
#pragma once
#include <stdint.h>

%s
static const struct {
    uint8_t name[32];  // SHA-256 of the DER name
    uint16_t bytes;
    const uint8_t *key;  // SubjectPublicKeyInfo in DER
} roots[] = {
%s};
""" % (certifi.__version__, keys, table), newline="\n")

"""Generate the ESP32 x509 root CA bundle from the Mozilla CA store (certifi).

Used as a PlatformIO pre-build script so that HTTPS connections are validated
against the standard set of public root CAs (via WiFiClientSecure::setCACertBundle)
instead of pinning individual certificates or disabling validation.

Output format (as parsed by Arduino-ESP32's esp_crt_bundle.c / ESP-IDF gen_crt_bundle.py):
  u16 BE  number of certificates
  repeated, sorted by subject DER:
    u16 BE  subject name length
    u16 BE  public key (SubjectPublicKeyInfo) length
    subject name DER
    SubjectPublicKeyInfo DER

Can also be run directly:  python tools/gen_crt_bundle.py [output.bin]
"""

import base64
import os
import re
import struct
import sys

OUTPUT_REL = os.path.join("data", "cert", "x509_crt_bundle.bin")


def _read_tlv(buf, pos):
    """Returns (tag, content_start, content_end, element_end) for the DER element at pos."""
    tag = buf[pos]
    length = buf[pos + 1]
    hdr = 2
    if length & 0x80:
        n = length & 0x7F
        if n == 0 or n > 4:
            raise ValueError("unsupported DER length")
        length = int.from_bytes(buf[pos + 2 : pos + 2 + n], "big")
        hdr += n
    start = pos + hdr
    return tag, start, start + length, start + length


def _subject_and_spki(der):
    _, cert_start, _, _ = _read_tlv(der, 0)  # Certificate SEQUENCE
    _, tbs_start, tbs_end, _ = _read_tlv(der, cert_start)  # TBSCertificate SEQUENCE
    pos = tbs_start
    fields = []
    while pos < tbs_end:
        tag, _, _, end = _read_tlv(der, pos)
        fields.append((tag, pos, end))
        pos = end
    if fields and fields[0][0] == 0xA0:  # optional [0] version
        fields = fields[1:]
    # serial, signature, issuer, validity, subject, subjectPublicKeyInfo
    if len(fields) < 6:
        raise ValueError("truncated TBSCertificate")
    subject = der[fields[4][1] : fields[4][2]]
    spki = der[fields[5][1] : fields[5][2]]
    return subject, spki


def build_bundle(pem_text):
    entries = {}
    for b64 in re.findall(
        r"-----BEGIN CERTIFICATE-----(.+?)-----END CERTIFICATE-----", pem_text, re.S
    ):
        der = base64.b64decode("".join(b64.split()))
        subject, spki = _subject_and_spki(der)
        entries.setdefault(subject, spki)
    out = bytearray(struct.pack(">H", len(entries)))
    for subject in sorted(entries):
        spki = entries[subject]
        out += struct.pack(">HH", len(subject), len(spki)) + subject + spki
    return bytes(out), len(entries)


def generate(output_path):
    import certifi

    with open(certifi.where(), "r", encoding="utf-8") as f:
        bundle, count = build_bundle(f.read())
    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    old = None
    if os.path.exists(output_path):
        with open(output_path, "rb") as f:
            old = f.read()
    if old != bundle:
        with open(output_path, "wb") as f:
            f.write(bundle)
        print("gen_crt_bundle: wrote %d root CAs (%d bytes) to %s" % (count, len(bundle), output_path))
    return count


try:
    Import("env")  # noqa: F821  (provided by PlatformIO/SCons)
    generate(os.path.join(env.subst("$PROJECT_DIR"), OUTPUT_REL))  # noqa: F821
except NameError:
    if __name__ == "__main__":
        generate(sys.argv[1] if len(sys.argv) > 1 else OUTPUT_REL)

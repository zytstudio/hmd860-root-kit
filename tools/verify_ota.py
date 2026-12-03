"""Local re-implementation of AOSP recovery's whole-file OTA signature check."""
import sys, struct, hashlib
from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding

FOOTER = 6
EOCD = 22


def parse_tlv(buf, pos):
    tag = buf[pos]
    pos += 1
    l = buf[pos]
    pos += 1
    if l & 0x80:
        n = l & 0x7F
        l = int.from_bytes(buf[pos:pos + n], "big")
        pos += n
    return tag, buf[pos:pos + l], pos + l


def read_pkcs7(buf):
    # ContentInfo SEQUENCE
    tag, ci, _ = parse_tlv(buf, 0)
    assert tag == 0x30, "ContentInfo not SEQUENCE"
    pos = 0
    # first child: OID
    t, oid, pos = parse_tlv(ci, pos)
    assert t == 0x06, "missing contentType OID"
    # second child: [0] constructed
    t, app, pos = parse_tlv(ci, pos)
    assert (t & 0xE0) == 0xA0, "expected context constructed"
    # SignedData SEQUENCE
    t, sd, _ = parse_tlv(app, 0)
    assert t == 0x30, "SignedData not SEQUENCE"
    p = 0
    t, ver, p = parse_tlv(sd, p)          # version
    t, digests, p = parse_tlv(sd, p)      # digestAlgorithms
    t, encap, p = parse_tlv(sd, p)        # encapContentInfo
    # skip context-constructed certs
    while sd[p] & 0xE0 == 0xA0:
        t, junk, p = parse_tlv(sd, p)
    t, signer_set, p = parse_tlv(sd, p)
    assert t == 0x31, "signerInfos not SET"
    t, si, _ = parse_tlv(signer_set, 0)
    assert t == 0x30, "SignerInfo not SEQUENCE"
    q = 0
    for _ in range(4):
        t, v, q = parse_tlv(si, q)
    t, sig, q = parse_tlv(si, q)
    assert t == 0x04, "signature not OCTET STRING"
    return sig


def verify(path, cert_path):
    data = open(path, "rb").read()
    L = len(data)
    footer = data[L - FOOTER:]
    assert footer[2] == 0xFF and footer[3] == 0xFF, "bad footer magic"
    comment_size = footer[4] | (footer[5] << 8)
    sig_start = footer[0] | (footer[1] << 8)
    assert sig_start <= comment_size, "sig_start > comment_size"
    assert sig_start > FOOTER, "sig_start in footer"
    eocd_size = comment_size + EOCD
    assert L >= eocd_size
    signed_len = L - eocd_size + EOCD - 2
    eocd = L - eocd_size
    assert data[eocd:eocd + 4] == b"PK\x05\x06", "EOCD magic missing"
    for i in range(4, eocd_size - 3):
        if data[eocd + i:eocd + i + 4] == b"PK\x05\x06":
            raise AssertionError("EOCD marker after start")
    sig_blob = data[L - sig_start:L - FOOTER]
    cert = x509.load_pem_x509_certificate(open(cert_path, "rb").read())
    pub = cert.public_key()
    body = data[:signed_len]
    ok = False
    for name, habs, ctor in [
        ("sha1", hashlib.sha1, hashes.SHA1),
        ("sha256", hashlib.sha256, hashes.SHA256),
    ]:
        try:
            pub.verify(read_pkcs7(sig_blob), body, padding.PKCS1v15(), ctor())
            print("VERIFIED with", name, "signed_len", signed_len, "cmt", comment_size, "sig", sig_start)
            ok = True
            break
        except Exception as e:
            print("  try", name, "failed:", type(e).__name__)
    if not ok:
        raise SystemExit("SIGNATURE INVALID")


if __name__ == "__main__":
    verify(sys.argv[1], sys.argv[2])

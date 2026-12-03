"""
Sign an Android OTA zip the way AOSP signapk -w does:
PKCS#7 (no signed attributes) in the zip comment, digest over everything
before the EOCD comment-length field.

Usage: python sign_ota.py <in.zip> <out.zip> <key.pk8> {sha1|sha256}
"""
import sys, struct, hashlib
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, utils


def dlen(n):
    if n < 0x80:
        return bytes([n])
    b = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(b)]) + b


def tlv(tag, content):
    return bytes([tag]) + dlen(len(content)) + content


def dint(n):
    b = n.to_bytes(max(1, (n.bit_length() + 8) // 8), "big")
    if b[0] & 0x80:
        b = b"\x00" + b
    return tlv(0x02, b)


def dseq(*items):
    return tlv(0x30, b"".join(items))


def dset(*items):
    return tlv(0x31, b"".join(items))


def doid(dotted):
    parts = [int(x) for x in dotted.split(".")]
    out = bytes([40 * parts[0] + parts[1]])
    for p in parts[2:]:
        if p < 0x80:
            out += bytes([p])
        else:
            enc = []
            while p:
                enc.insert(0, p & 0x7F)
                p >>= 7
            for i in range(len(enc) - 1):
                enc[i] |= 0x80
            out += bytes(enc)
    return tlv(0x06, out)


def doctet(b):
    return tlv(0x04, b)


def dnull():
    return b"\x05\x00"


def build_pkcs7(sig, mode):
    digest_alg = dseq(doid("1.3.14.3.2.26" if mode == "sha1" else "2.16.840.1.101.3.4.2.1"), dnull())
    sig_alg = dseq(doid("1.2.840.113549.1.1.1"), dnull())
    sid = dseq(dseq(), dint(1))
    signer_info = dseq(dint(1), sid, digest_alg, sig_alg, doctet(sig))
    signed_data = dseq(
        dint(1),
        dset(digest_alg),
        dseq(doid("1.2.840.113549.1.7.1")),
        dset(signer_info),
    )
    return dseq(doid("1.2.840.113549.1.7.2"), tlv(0xA0, signed_data))


def main():
    inp, outp, keyp, mode = sys.argv[1:5]
    data = open(inp, "rb").read()
    if data[-2:] != b"\x00\x00":
        raise SystemExit("input zip must have empty comment (last 2 bytes must be 0xFF..) got %r" % data[-2:])
    body = data[:-2]
    digest = (hashlib.sha1 if mode == "sha1" else hashlib.sha256)(body).digest()
    key = serialization.load_der_private_key(open(keyp, "rb").read(), password=None)
    alg = hashes.SHA1() if mode == "sha1" else hashes.SHA256()
    sig = key.sign(digest, padding.PKCS1v15(), utils.Prehashed(alg))
    pkcs7 = build_pkcs7(sig, mode)
    csize = len(pkcs7) + 6
    if csize >= 65536:
        raise SystemExit("signature too large")
    out = body + struct.pack("<H", csize) + pkcs7 + struct.pack("<H", csize) + b"\xff\xff" + struct.pack("<H", csize)
    open(outp, "wb").write(out)
    print("signed", outp, "mode", mode, "sig", len(sig), "comment", csize, "total", len(out))


if __name__ == "__main__":
    main()

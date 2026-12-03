"""Build the OTA zip skeleton (unsigned)."""
import sys, os, zipfile

out = sys.argv[1]
binary = sys.argv[2]
script = sys.argv[3] if len(sys.argv) > 3 else None
meta = sys.argv[4] if len(sys.argv) > 4 else None

os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
if os.path.exists(out):
    os.remove(out)

with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    if meta and os.path.exists(meta):
        z.write(meta, "META-INF/com/android/metadata")
    z.write(binary, "META-INF/com/google/android/update-binary")
    if script:
        z.write(script, "META-INF/com/google/android/updater-script")
    else:
        zi = zipfile.ZipInfo("META-INF/com/google/android/updater-script")
        zi.compress_type = zipfile.ZIP_DEFLATED
        z.writestr(zi, "# dummy\n")

data = open(out, "rb").read()
if data[-2:] != b"\x00\x00":
    raise SystemExit("zip comment not empty: %r" % data[-2:])
print("built", out, len(data), "bytes")

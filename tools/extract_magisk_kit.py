"""
Extract the Magisk boot-patching kit (arm64) from a Magisk APK.

Usage:
    python extract_magisk_kit.py <Magisk.apk> <output_dir>

The output dir can be pushed to /data/local/tmp/magisk on the device:
    adb push <output_dir>/. /data/local/tmp/magisk/
    adb shell "chmod 755 /data/local/tmp/magisk/*"
"""
import os
import sys
import zipfile

# APK path -> kit file name
MAPPING = {
    "lib/arm64-v8a/libmagiskboot.so": "magiskboot",
    "lib/arm64-v8a/libmagiskinit.so": "magiskinit",
    "lib/arm64-v8a/libmagisk.so": "magisk",
    "lib/arm64-v8a/libinit-ld.so": "init-ld",
    "lib/arm64-v8a/libbusybox.so": "busybox",
    "assets/stub.apk": "stub.apk",
    "assets/boot_patch.sh": "boot_patch.sh",
    "assets/util_functions.sh": "util_functions.sh",
}


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 1
    apk, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    with zipfile.ZipFile(apk) as z:
        names = set(z.namelist())
        missing = [s for s in MAPPING if s not in names]
        if missing:
            print("missing entries in APK:", missing)
            return 2
        for src, dst in MAPPING.items():
            data = z.read(src)
            path = os.path.join(out, dst)
            with open(path, "wb") as f:
                f.write(data)
            if dst not in ("stub.apk", "boot_patch.sh", "util_functions.sh"):
                try:
                    os.chmod(path, 0o755)
                except OSError:
                    pass
            print(f"{dst:20s} {len(data)}")
    print("kit written to", out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

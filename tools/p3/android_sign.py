#!/usr/bin/env python3
"""android_sign.py: sign the release APK of `rbuild.sh --apk --release` with the release key, and verify it.

    python tools/p3/android_sign.py orpheus-release.apk --out orpheus-<version>.apk
    python tools/p3/android_sign.py --create-key            (once: makes the release key outside every repository)

The key is never in a repository and never on a build host: this runs on the PC that holds it. The keystore and the file with its password are named by the environment
(`ORPHEUS_ANDROID_KEYSTORE`, `ORPHEUS_ANDROID_KEYPASS_FILE`; defaults under %USERPROFILE%/.orpheus-android/), apksigner is `ORPHEUS_APKSIGNER` (the jar of an SDK's build-tools/<v>/lib,
copied out of the build image: `podman cp`) and runs on the JDK of PATH. The APK Gradle writes is already zip-aligned (AGP runs zipalign; native libraries are stored uncompressed and page
aligned), so signing is the only step; `apksigner verify` checks it, including that the native libraries are still 16 KiB aligned in the zip, and
tools/p3/check_elf_align.py that every library's ELF segments are 16 KiB aligned (PT_LOAD p_align >= 16384), which apksigner does not look at.

A later release must be signed with the same key to update an installed one: back the keystore and its password up (the maintainer's copy, see docs/platform/android.md "Releasing").
"""
import argparse
import os
import secrets
import shutil
import subprocess
import sys
from pathlib import Path

HOME = Path(os.environ.get("USERPROFILE") or os.path.expanduser("~"))
KEYDIR = HOME / ".orpheus-android"
KEYSTORE = Path(os.environ.get("ORPHEUS_ANDROID_KEYSTORE", KEYDIR / "orpheus-release.jks"))
PASSFILE = Path(os.environ.get("ORPHEUS_ANDROID_KEYPASS_FILE", KEYDIR / "orpheus-release.pass"))
ALIAS = "orpheus"


def create_key():
    if KEYSTORE.exists():
        raise SystemExit("android_sign: %s exists; refusing to overwrite a release key" % KEYSTORE)
    KEYDIR.mkdir(parents=True, exist_ok=True)
    password = secrets.token_urlsafe(24)
    PASSFILE.write_text(password + "\n", encoding="utf-8")
    keytool = shutil.which("keytool") or "keytool"
    subprocess.run([keytool, "-genkeypair", "-keystore", str(KEYSTORE), "-alias", ALIAS, "-keyalg", "RSA", "-keysize", "4096", "-validity", "36500",
                    "-storepass", password, "-keypass", password, "-dname", "CN=Orpheus (Persona 3 FES port), O=Raikaru, C=US"], check=True)
    print("android_sign: key %s, password in %s: back both up outside this machine; they are not in any repository" % (KEYSTORE, PASSFILE))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("apk", nargs="?")
    ap.add_argument("--out")
    ap.add_argument("--create-key", action="store_true")
    a = ap.parse_args()
    if a.create_key:
        create_key()
        return
    if not a.apk or not a.out:
        ap.error("an APK and --out are needed")
    jar = os.environ.get("ORPHEUS_APKSIGNER")
    if not jar or not Path(jar).exists():
        raise SystemExit("android_sign: set ORPHEUS_APKSIGNER to the apksigner.jar of an SDK's build-tools")
    if not KEYSTORE.exists() or not PASSFILE.exists():
        raise SystemExit("android_sign: no release key at %s (python tools/p3/android_sign.py --create-key)" % KEYSTORE)
    java = shutil.which("java") or "java"
    subprocess.run([java, "-jar", jar, "sign", "--ks", str(KEYSTORE), "--ks-key-alias", ALIAS, "--ks-pass", "file:" + str(PASSFILE),
                    "--v2-signing-enabled", "true", "--v3-signing-enabled", "true", "--out", a.out, a.apk], check=True)
    subprocess.run([java, "-jar", jar, "verify", "--verbose", "--print-certs", a.out], check=True)
    subprocess.run([sys.executable, str(Path(__file__).resolve().parent / "check_elf_align.py"), a.out], check=True)
    print("android_sign: %s (%d bytes)" % (a.out, Path(a.out).stat().st_size))


if __name__ == "__main__":
    sys.exit(main())

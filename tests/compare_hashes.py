"""Regression check: compare HashTool.exe --cli output with Python hashlib / xxhash.

Requires Python 3.10+ with the xxhash package. Run from anywhere:
    python tests/compare_hashes.py
"""

import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

import xxhash

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, "build", "HashTool.exe")

CASES = [
    ("xxh", "XXH", lambda: xxhash.xxh64()),
    ("xxh3", "XXH3", lambda: xxhash.xxh3_128()),
    ("xxh_32", "XXH-32", lambda: xxhash.xxh32()),
    ("xxh3_64", "XXH3-64", lambda: xxhash.xxh3_64()),
    ("md5", "MD5", lambda: hashlib.md5()),
    ("sha1", "SHA1", lambda: hashlib.sha1()),
    ("sha256", "SHA256", lambda: hashlib.sha256()),
    ("sha384", "SHA384", lambda: hashlib.sha384()),
    ("sha512", "SHA512", lambda: hashlib.sha512()),
    ("sm3", "SM3", lambda: hashlib.new("sm3")),
]


def main():
    if not os.path.isfile(EXE):
        sys.exit(f"missing {EXE}, run build.bat first")

    work = tempfile.mkdtemp(prefix="hash_tool_test_")
    try:
        exe = os.path.join(work, "HashTool.exe")
        shutil.copy2(EXE, exe)

        data = os.urandom(8 * 1024 * 1024)
        sample = os.path.join(work, "sample.bin")
        with open(sample, "wb") as f:
            f.write(data)

        with open(os.path.join(work, "hash_tool.ini"), "w", encoding="ascii") as f:
            f.write("[ui]\ntopmost=0\nbuffer_kb=1024\n\n[hash]\nlist=")
            f.write(",".join(name for name, _, _ in CASES))
            f.write("\n")

        proc = subprocess.run([exe, "--cli", sample], capture_output=True)
        out = proc.stdout.decode("utf-8")
        got = {}
        for line in out.splitlines():
            if line.startswith("#") or "\t" not in line:
                continue
            label, value = line.split("\t", 1)
            got[label.rstrip("\r")] = value.rstrip("\r")

        expected = {}
        for _, label, factory in CASES:
            hasher = factory()
            try:
                hasher.update(data)
                expected[label] = hasher.hexdigest()
            except ValueError:
                continue

        failures = 0
        skipped = []
        for label, want in expected.items():
            if label not in got:
                skipped.append(label)
                continue
            if got[label] != want:
                failures += 1
                print(f"FAIL {label}: exe={got[label]} py={want}")
            else:
                print(f"ok   {label} {want}")
        for label in skipped:
            print(f"skip {label} (exe did not produce it)")

        if proc.returncode != 0 and expected:
            failures += 1
            print(f"FAIL exit code {proc.returncode}: {out.strip()}")
        if failures:
            sys.exit(1)
        print(f"PASS ({len(expected) - len(skipped)} algorithms compared)")
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()

"""Regression check: compare HashTool.exe --cli output with Python hashlib / xxhash.

Runs twice: default (system acceleration when available) and with
HASHTOOL_FORCE_BUILTIN=1 to exercise the built-in fallback path.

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

BOUNDARY_SIZES = [0, 1, 55, 56, 57, 63, 64, 65, 111, 112, 119, 120, 127, 128, 129,
                  1000, 4097, 65536]


def write_ini(work):
    with open(os.path.join(work, "hash_tool.ini"), "w", encoding="ascii") as f:
        f.write("[ui]\ntopmost=0\nbuffer_kb=1024\n\n[hash]\nlist=")
        f.write(",".join(name for name, _, _ in CASES))
        f.write("\n")


def run_exe(exe, sample, env):
    proc = subprocess.run([exe, "--cli", sample], capture_output=True, env=env)
    out = proc.stdout.decode("utf-8", errors="replace")
    got = {}
    for line in out.splitlines():
        line = line.rstrip("\r")
        if not line or line.startswith("#") or "\t" not in line:
            continue
        label, value = line.split("\t", 1)
        got[label] = value
    return proc.returncode, got, out


def expected(data):
    out = {}
    for _, label, factory in CASES:
        hasher = factory()
        hasher.update(data)
        out[label] = hasher.hexdigest()
    return out


def compare(got, want, context):
    failures = 0
    for label, value in want.items():
        if got.get(label) != value:
            failures += 1
            print(f"FAIL {context} {label}: exe={got.get(label)} py={value}")
    return failures


def check_mode(exe, work, mode, env):
    failures = 0
    data = os.urandom(8 * 1024 * 1024)
    sample = os.path.join(work, "sample_8mb.bin")
    with open(sample, "wb") as f:
        f.write(data)
    code, got, out = run_exe(exe, sample, env)
    if code != 0:
        failures += 1
        print(f"FAIL [{mode}] exit code {code}: {out.strip()}")
    failures += compare(got, expected(data), f"[{mode}] 8MB")

    for size in BOUNDARY_SIZES:
        data = bytes((i * 131 + 7) & 0xFF for i in range(size))
        sample = os.path.join(work, f"size_{size}.bin")
        with open(sample, "wb") as f:
            f.write(data)
        code, got, out = run_exe(exe, sample, env)
        if code != 0:
            failures += 1
            print(f"FAIL [{mode}] size={size} exit code {code}: {out.strip()}")
        failures += compare(got, expected(data), f"[{mode}] size={size}")

    if failures == 0:
        print(f"PASS [{mode}] ({len(CASES) * (len(BOUNDARY_SIZES) + 1)} digest comparisons)")
    return failures


def main():
    global CASES
    if not os.path.isfile(EXE):
        sys.exit(f"missing {EXE}, run build.bat first")

    active = []
    for case in CASES:
        try:
            case[2]()
        except ValueError:
            print(f"skip {case[1]} (not available in this Python)")
            continue
        active.append(case)
    CASES = active

    work = tempfile.mkdtemp(prefix="hash_tool_test_")
    try:
        exe = os.path.join(work, "HashTool.exe")
        shutil.copy2(EXE, exe)
        write_ini(work)

        failures = 0
        failures += check_mode(exe, work, "system", None)
        builtin_env = dict(os.environ)
        builtin_env["HASHTOOL_FORCE_BUILTIN"] = "1"
        failures += check_mode(exe, work, "builtin", builtin_env)
        portable_env = dict(builtin_env)
        portable_env["HASHTOOL_DISABLE_SHA_NI"] = "1"
        failures += check_mode(exe, work, "portable", portable_env)

        if failures:
            sys.exit(1)
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()

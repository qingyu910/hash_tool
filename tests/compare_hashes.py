"""Regression check: compare HashTool.exe --cli output with Python hashlib / xxhash.

Runs three modes: system acceleration when available, HASHTOOL_FORCE_BUILTIN=1,
and HASHTOOL_DISABLE_SHA_NI=1 to exercise both fallback paths.

Requires Python 3.10+. The xxhash package is optional; XXH cases are skipped
when it is missing. Run from anywhere:
    python tests/compare_hashes.py
"""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

try:
    import xxhash
    HAVE_XXHASH = True
except ImportError:
    xxhash = None
    HAVE_XXHASH = False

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


def write_ini_list(work, names):
    with open(os.path.join(work, "hash_tool.ini"), "w", encoding="ascii") as f:
        f.write("[ui]\ntopmost=0\nbuffer_kb=1024\n\n[hash]\nlist=")
        f.write(",".join(names))
        f.write("\n")


def write_ini(work):
    write_ini_list(work, [name for name, _, _ in CASES])


def parse_bytes(out):
    match = re.search(r"^# bytes=(\d+)\s*$", out, re.MULTILINE)
    return int(match.group(1)) if match else None


def run_exe(exe, sample, env):
    try:
        proc = subprocess.run([exe, "--cli", sample], capture_output=True, env=env,
                              timeout=120)
    except subprocess.TimeoutExpired:
        return -999, {}, "timeout"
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


def check_bytes(out, path, context):
    reported = parse_bytes(out)
    actual = os.path.getsize(path)
    if reported != actual:
        print(f"FAIL {context} bytes: exe={reported} file={actual}")
        return 1
    return 0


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
    else:
        failures += check_bytes(out, sample, f"[{mode}] 8MB")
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
        else:
            failures += check_bytes(out, sample, f"[{mode}] size={size}")
        failures += compare(got, expected(data), f"[{mode}] size={size}")

    if failures == 0:
        print(f"PASS [{mode}] ({len(CASES) * (len(BOUNDARY_SIZES) + 1)} digest comparisons)")
    return failures


def check_cli_edges(exe, work):
    failures = 0
    sample = os.path.join(work, "edge.bin")
    with open(sample, "wb") as f:
        f.write(b"edge")

    proc = subprocess.run([exe, "--cli"], capture_output=True, timeout=30)
    if proc.returncode != 2:
        failures += 1
        print(f"FAIL cli no-arg exit code {proc.returncode}")

    proc = subprocess.run([exe, "--cli", sample, "extra"], capture_output=True, timeout=30)
    if proc.returncode != 2:
        failures += 1
        print(f"FAIL cli extra-arg exit code {proc.returncode}")

    write_ini_list(work, ["bogus"])
    code, got, out = run_exe(exe, sample, None)
    if code != 1 or "# error=" not in out:
        failures += 1
        print(f"FAIL cli empty-algorithm list: exit={code} out={out.strip()}")

    write_ini_list(work, ["md5"])
    missing = os.path.join(work, "missing.bin")
    code, got, out = run_exe(exe, missing, None)
    if code != 1 or "# error=" not in out:
        failures += 1
        print(f"FAIL cli missing file: exit={code} out={out.strip()}")

    write_ini_list(work, ["xxh_64", "xxh3_128", "xxh", "xxh3", "md5", "md5", "bogus"])
    code, got, out = run_exe(exe, sample, None)
    expected_labels = {"XXH", "XXH3", "MD5"}
    if code != 0 or set(got) != expected_labels:
        failures += 1
        print(f"FAIL cli aliases/duplicates: exit={code} labels={sorted(got)}")
    else:
        failures += check_bytes(out, sample, "cli aliases")

    if failures == 0:
        print("PASS cli edge cases")
    return failures


def main():
    global CASES
    if not os.path.isfile(EXE):
        sys.exit(f"missing {EXE}, run build.bat first")

    active = []
    for case in CASES:
        if not HAVE_XXHASH and case[0].startswith("xxh"):
            print(f"skip {case[1]} (pip install xxhash)")
            continue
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
        failures += check_cli_edges(exe, work)

        if failures:
            sys.exit(1)
    finally:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()

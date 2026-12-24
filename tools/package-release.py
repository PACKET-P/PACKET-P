#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
"""Package a built image as a PACKET/P release (docs/RELEASE-AND-TEST-PLAN.md "What a release carries").

  tools/package-release.py --version v0.1.0b1 [--board dm32|dm36|mduv380|dm1701] [--out dist] [--toolchain "csky-elf-gcc ..."]

Run after tools/prepare.sh and tools/build-image.sh [BOARD=<board>] RELEASE=<version>, once per radio.
RadioFoundry's tools/release.py in build/rf writes the manifest the web flasher reads (format rfoundry-release/1),
with PACKET/P's configuration (tools/build-image.sh BOARD=<board> --print-config) for its features; this renames the
files to packetp-<board>-<version>.bin/.json and adds PACKET/P's fields:
  product        "packetp"
  git, git_full  this repository's commit (release.py would put build/rf's throwaway one), git_time its time
  radiofoundry   the base: {"commit": the pin, "date": the pin's commit date}
  packet_modes   the NinoTNC modes this radio's build carries and how (tools/packet_modes.py), for the site's table
Into --out: packetp-<board>-<version>.bin, .json, .elf, .map, LICENSE and SHA256SUMS (over every file in --out, so
radios packaged one after the other into the same directory are all in it).
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RF = os.path.join(ROOT, "build", "rf")
sys.path.insert(0, os.path.join(ROOT, "tools"))
import packet_modes  # noqa: E402


def run(*cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, text=True, **kw).stdout.strip()


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--board", default="dm32", help="the radio (tools/build-image.sh BOARD=)")
    ap.add_argument("--out", default=os.path.join(ROOT, "dist"))
    ap.add_argument("--toolchain", help="the compiler's --version line (default: release.py asks the board's compiler)")
    args = ap.parse_args()

    if subprocess.run([sys.executable, os.path.join(RF, "tools", "release_version.py"), "check", args.version]).returncode:
        return 2
    BOARD = args.board
    image = os.path.join(ROOT, "build", "rfoundry_%s_packet.bin" % BOARD)
    if not os.path.isfile(image):
        print("package-release: no %s: run tools/build-image.sh BOARD=%s RELEASE=%s first"
              % (image, BOARD, args.version), file=sys.stderr)
        return 1
    commit = run("git", "-C", ROOT, "rev-parse", "HEAD")
    if run("git", "-C", ROOT, "status", "--porcelain", "--", "src", "patches", "tools"):
        print("package-release: the tree has uncommitted changes: a release is built from a commit", file=sys.stderr)
        return 1
    pin = run("sh", "-c", ". tools/pin.sh && echo $RF_PIN", cwd=ROOT)
    config = run("sh", os.path.join(ROOT, "tools", "build-image.sh"), "BOARD=" + BOARD, "--print-config")

    tmp = os.path.join(ROOT, "build", "release-tmp-" + BOARD)
    shutil.rmtree(tmp, ignore_errors=True)
    # release.py asks make for the build's features: the make it runs takes PACKET/P's switches from MAKEFLAGS
    env = dict(os.environ, MAKEFLAGS="-- " + config)	# after --: variable definitions, not flags
    cmd = [sys.executable, os.path.join(RF, "tools", "release.py"), "--board", BOARD, "--version", args.version,
           "--bin", image, "--out", tmp, "--git", commit]
    if args.toolchain:
        cmd += ["--toolchain", args.toolchain]
    subprocess.run(cmd, check=True, env=env)

    name = "packetp-%s-%s" % (BOARD, args.version)
    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(tmp, "rfoundry-%s-%s.json" % (BOARD, args.version)), encoding="utf-8") as f:
        man = json.load(f)
    man["image"]["file"] = name + ".bin"
    man["product"] = "packetp"
    man["git"] = commit[:8]
    man["git_full"] = commit
    man["git_time"] = int(run("git", "-C", ROOT, "show", "-s", "--format=%ct", commit))
    pin_date = ""
    try:
        pin_date = run("git", "-C", run("sh", "-c", ". tools/pin.sh && rf_repo", cwd=ROOT), "show", "-s",
                       "--format=%cs", pin)
    except subprocess.CalledProcessError:
        pass
    man["radiofoundry"] = {"commit": pin, "date": pin_date}
    man["packet_modes"] = packet_modes.modes(BOARD)
    shutil.copy(os.path.join(tmp, "rfoundry-%s-%s.bin" % (BOARD, args.version)), os.path.join(args.out, name + ".bin"))
    with open(os.path.join(args.out, name + ".json"), "w", encoding="utf-8") as f:
        json.dump(man, f, indent=2)
        f.write("\n")
    for ext in ("elf", "map"):
        shutil.copy(os.path.join(ROOT, "build", "rfoundry_%s_packet.%s" % (BOARD, ext)),
                    os.path.join(args.out, name + "." + ext))
    shutil.copy(os.path.join(ROOT, "LICENSE"), os.path.join(args.out, "LICENSE"))
    shutil.rmtree(tmp)

    files = sorted(f for f in os.listdir(args.out) if f != "SHA256SUMS")
    with open(os.path.join(args.out, "SHA256SUMS"), "w") as f:
        for fn in files:
            f.write("%s  %s\n" % (sha256(os.path.join(args.out, fn)), fn))
    print("package-release: %s in %s" % (", ".join(files), args.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())

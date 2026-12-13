# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
"""MixDome's packages for a release.

    python tools/package.py [--no-build] [--iscc <ISCC.exe>] [--out <folder>]
    python tools/package.py --check-only [--out <folder>]

Builds Release from clean (`tools\\build.cmd Release`: the core's tests, the plug-in hosted with no DAW
(`activation_test`) and Steinberg's validator run in it; every host holding MixDome must be closed
first), then makes, in `dist/`:

    MixDome-<v>-setup.exe   the installer (installer/mixdome.iss, Inno Setup 7)
    MixDome-<v>.zip         MixDome-<v>/: MixDome.vst3/..., README.md, README.vi.md,
                            docs/images/..., LICENSE.txt, THIRD_PARTY_NOTICES.md
    MixDome-<v>.sha256      both files' SHA-256, as `sha256sum` prints them

and checks them: every file in the zip, with each picture and video the user guide shows; the
bundle in it the one just built, byte for byte; the version the same in CMakeLists.txt, the module's moduleinfo.json, the installer's own version and
its file name. What the installer puts where is checked by installing it.

The version comes from CMakeLists.txt (0.0.2.0 is written 0.0.2). Inno Setup's compiler from
--iscc, else MIXDOME_ISCC, else ../InnoSetup7/ISCC.exe beside this repository.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "Release"
BUNDLE = BUILD / "VST3" / "Release" / "MixDome.vst3"
DOCS = [(ROOT / "README.md", "README.md"),
        (ROOT / "README.vi.md", "README.vi.md"),
        (ROOT / "LICENSE", "LICENSE.txt"),
        (ROOT / "THIRD_PARTY_NOTICES.md", "THIRD_PARTY_NOTICES.md")]
# the user guide's pictures and videos, where its links look for them (the installer takes the same folder)
DOCS += [(p, f"docs/images/{p.name}") for p in sorted((ROOT / "docs" / "images").iterdir()) if p.is_file()]


def version() -> str:
    m = re.search(r"project\s*\(\s*MixDome\s+VERSION\s+([0-9.]+)", (ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    if not m:
        raise SystemExit("no VERSION in CMakeLists.txt")
    parts = m.group(1).split(".")
    while len(parts) > 3 and parts[-1] == "0":
        parts.pop()
    return ".".join(parts)


def module_version() -> str:
    text = (BUNDLE / "Contents" / "Resources" / "moduleinfo.json").read_text(encoding="utf-8")
    m = re.search(r'"Version"\s*:\s*"([0-9.]+)"', text)
    return m.group(1) if m else ""


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def bundle_files() -> list[Path]:
    return sorted(p for p in BUNDLE.rglob("*") if p.is_file())


def build() -> None:
    held = subprocess.run(["powershell", "-NoProfile", "-Command",
                           "Get-Process | ForEach-Object { try { if ($_.Modules | Where-Object { $_.ModuleName -eq 'MixDome.vst3' }) { $_.ProcessName } } catch {} }"],
                          capture_output=True, text=True).stdout.split()
    if held:
        raise SystemExit("close these first, they hold MixDome.vst3: " + ", ".join(sorted(set(held))))
    if BUILD.exists():
        shutil.rmtree(BUILD)
    r = subprocess.run(["cmd", "/c", str(ROOT / "tools" / "build.cmd"), "Release"], cwd=ROOT)
    if r.returncode != 0:
        raise SystemExit("the Release build failed")


def iscc_path(given: str | None) -> Path:
    for c in (given, os.environ.get("MIXDOME_ISCC"), str(ROOT.parent / "InnoSetup7" / "ISCC.exe")):
        if c and Path(c).is_file():
            return Path(c)
    raise SystemExit("Inno Setup 7's ISCC.exe not found (--iscc, MIXDOME_ISCC or ../InnoSetup7)")


def make(out: Path, iscc: Path, v: str) -> tuple[Path, Path]:
    out.mkdir(parents=True, exist_ok=True)
    setup = out / f"MixDome-{v}-setup.exe"
    zpath = out / f"MixDome-{v}.zip"
    for p in (setup, zpath, out / f"MixDome-{v}.sha256"):
        p.unlink(missing_ok=True)
    r = subprocess.run([str(iscc), "/Q", f"/DMixDomeVersion={v}", f"/DBundle={BUNDLE}", f"/DRepo={ROOT}", f"/O{out}",
                        str(ROOT / "installer" / "mixdome.iss")], cwd=ROOT)
    if r.returncode != 0 or not setup.is_file():
        raise SystemExit("Inno Setup failed")
    top = f"MixDome-{v}"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in bundle_files():
            z.write(p, f"{top}/MixDome.vst3/{p.relative_to(BUNDLE).as_posix()}")
        for src, name in DOCS:
            z.write(src, f"{top}/{name}")
    (out / f"MixDome-{v}.sha256").write_text("".join(f"{sha256(p)} *{p.name}\n" for p in (setup, zpath)), encoding="utf-8", newline="\n")
    return setup, zpath


def file_version(path: Path) -> str:
    r = subprocess.run(["powershell", "-NoProfile", "-Command", f"(Get-Item -LiteralPath '{path}').VersionInfo.ProductVersion"],
                       capture_output=True, text=True)
    return r.stdout.strip()


def check(out: Path, v: str) -> int:
    setup, zpath = out / f"MixDome-{v}-setup.exe", out / f"MixDome-{v}.zip"
    bad = []
    if not setup.is_file() or not zpath.is_file():
        print(f"missing: {setup.name if not setup.is_file() else ''} {zpath.name if not zpath.is_file() else ''}")
        return 1
    mv = module_version()
    if mv not in (v, v + ".0"):
        bad.append(f"moduleinfo.json says {mv}, CMakeLists.txt {v}")
    sv = file_version(setup)
    if sv not in (v, v + ".0"):
        bad.append(f"the installer says {sv!r}, CMakeLists.txt {v}")
    top = f"MixDome-{v}"
    want = {f"{top}/MixDome.vst3/{p.relative_to(BUNDLE).as_posix()}": p for p in bundle_files()}
    want.update({f"{top}/{name}": src for src, name in DOCS})
    with zipfile.ZipFile(zpath) as z:
        names = set(z.namelist())
        for name, src in want.items():
            if name not in names:
                bad.append(f"not in the zip: {name}")
            elif z.read(name) != src.read_bytes():
                bad.append(f"in the zip but not as built: {name}")
        for name in sorted(names - set(want)):
            bad.append(f"in the zip and not expected: {name}")
    for guide in ("README.md", "README.vi.md"):
        for link in sorted(set(re.findall(r"\]\((docs/images/[^)]+)\)", (ROOT / guide).read_text(encoding="utf-8")))):
            if f"{top}/{link}" not in want:
                bad.append(f"shown in {guide} but not packaged: {link}")
    sums = (out / f"MixDome-{v}.sha256").read_text(encoding="utf-8")
    for p in (setup, zpath):
        if f"{sha256(p)} *{p.name}" not in sums:
            bad.append(f"its SHA-256 not as written: {p.name}")
    for b in bad:
        print("FAIL", b)
    print(f"{'FAIL' if bad else 'PASS'}: {setup.name} {setup.stat().st_size} bytes, {zpath.name} {zpath.stat().st_size} bytes "
          f"({len(want)} files), version {v}")
    return 1 if bad else 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--no-build", action="store_true", help="package the Release build as it is")
    ap.add_argument("--check-only", action="store_true")
    ap.add_argument("--iscc")
    ap.add_argument("--out", type=Path, default=ROOT / "dist")
    a = ap.parse_args()
    v = version()
    if not a.check_only:
        if not a.no_build:
            build()
        if not BUNDLE.is_dir():
            raise SystemExit(f"no bundle at {BUNDLE}")
        make(a.out, iscc_path(a.iscc), v)
    return check(a.out, v)


if __name__ == "__main__":
    sys.exit(main())

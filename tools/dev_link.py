# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 VerkCoding
"""Development link: let hosts load the plug-in straight from the build, without copying.

    python tools/dev_link.py [--config Release|Debug] [--folder user|system] [--remove]

Makes MixDome.vst3 in a VST3 folder a directory junction to build/<config>/VST3/<config>/MixDome.vst3.
Junctions need no administrator rights where the folder is writable:
  user    %LOCALAPPDATA%/Programs/Common/VST3   (the VST3 per-user location; writable)
  system  C:/Program Files/Common Files/VST3     (the VST3 global location; administrator only)
Only a junction made by this tool is replaced or removed; anything else at that path is left alone.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def is_junction(p: Path) -> bool:
    try:
        return bool(os.readlink(p))
    except OSError:
        return False


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--folder", default="user", choices=["user", "system"])
    ap.add_argument("--remove", action="store_true")
    a = ap.parse_args()
    target = ROOT / "build" / a.config / "VST3" / a.config / "MixDome.vst3"
    base = (Path(os.environ["LOCALAPPDATA"]) / "Programs" / "Common" / "VST3" if a.folder == "user"
            else Path(os.environ.get("COMMONPROGRAMFILES", r"C:\Program Files\Common Files")) / "VST3")
    link = base / "MixDome.vst3"
    if link.exists() or is_junction(link):
        if not is_junction(link):
            print(f"{link} exists and is not a junction: left alone")
            return 1
        os.rmdir(link)                      # removes the junction only, never its target's files
        print(f"removed junction {link}")
    if a.remove:
        return 0
    if not target.exists():
        print(f"no build at {target}: run tools\\build.cmd {a.config} first")
        return 1
    base.mkdir(parents=True, exist_ok=True)
    r = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], capture_output=True, text=True)
    print((r.stdout + r.stderr).strip())
    return r.returncode


if __name__ == "__main__":
    sys.exit(main())

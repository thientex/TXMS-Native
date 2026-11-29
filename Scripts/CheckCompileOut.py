#!/usr/bin/env python3
"""Production compile-out check for libTXMS.so (Part 18/19).

Production must expose only JNI_OnLoad, must not link liblog, must be stripped and must not
contain Debug strings or Debug Local paths. Debug builds are expected to contain the
markers; checking that keeps the scanner itself honest.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

debugMarkers = [
    "bootstrap started",
    "identity package=",
    "manager connected generation=",
    "initialize call=",
    "TXMS-Debug",
    "files/TXMS",
    "overrides.json",
    "inotify",
]
allowedExports = {"JNI_OnLoad"}


def ReadElf(readelf, arguments, library):
    return subprocess.run([readelf, *arguments, "-W", str(library)], check=True, capture_output=True,
                          text=True).stdout


def DefinedExports(readelf, library):
    exports = set()
    for line in ReadElf(readelf, ["--dyn-syms"], library).splitlines():
        fields = line.split()
        if len(fields) < 8 or not fields[0].rstrip(":").isdigit():
            continue
        symbolType, binding, index, name = fields[3], fields[4], fields[6], fields[7]
        if index == "UND" or binding == "LOCAL" or symbolType in ("SECTION", "FILE", "NOTYPE"):
            continue
        exports.add(name.split("@")[0])
    return exports


def NeededLibraries(readelf, library):
    return re.findall(r"\(NEEDED\).*?\[(.+?)\]", ReadElf(readelf, ["-d"], library))


def SectionNames(readelf, library):
    return set(re.findall(r"\]\s+(\.\S+)", ReadElf(readelf, ["-S"], library)))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--mode", required=True, choices=["debug-online", "debug-local", "production"])
    parser.add_argument("--library", required=True, type=Path)
    parser.add_argument("--readelf", required=True)
    arguments = parser.parse_args()

    data = arguments.library.read_bytes()
    foundMarkers = [marker for marker in debugMarkers if marker.encode() in data]
    exports = DefinedExports(arguments.readelf, arguments.library)
    needed = NeededLibraries(arguments.readelf, arguments.library)
    sections = SectionNames(arguments.readelf, arguments.library)

    problems = []
    if arguments.mode == "production":
        if foundMarkers:
            problems.append(f"debug markers present: {foundMarkers}")
        if exports - allowedExports:
            problems.append(f"unexpected exports: {sorted(exports - allowedExports)}")
        if "liblog.so" in needed:
            problems.append("links liblog.so")
        leftover = sorted(name for name in sections if name == ".symtab" or name.startswith(".debug"))
        if leftover:
            problems.append(f"not stripped: {leftover}")
    elif not foundMarkers:
        problems.append("debug build without debug markers; the scanner no longer matches the sources")

    if "JNI_OnLoad" not in exports:
        problems.append("JNI_OnLoad is not exported")

    print(f"compile-out mode={arguments.mode} exports={sorted(exports)} needed={needed} "
          f"debugMarkers={len(foundMarkers)}")
    for problem in problems:
        print(f"compile-out FAIL: {problem}", file=sys.stderr)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

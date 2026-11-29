#!/usr/bin/env python3
"""Verifies a downloaded TXMS package before it is published or integrated into an APK.

Checks the report checksum announced by the VPS, the identity fields of the report, the
exact file list with SHA-256 of every file, and the ELF header of libTXMS.so.
"""
import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

requiredFiles = [
    "libTXMS.so",
    "smali/TXMS/Bridge/NativeBridge.smali",
    "smali/TXMS/Bridge/ManagerConnection.smali",
    "Integration/InitCall.smali",
    "Integration/ManifestEntries.xml",
]
elfMachineAarch64 = 183


class VerificationError(Exception):
    pass


def Sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def Require(condition, message):
    if not condition:
        raise VerificationError(message)


def VerifyElf(path):
    header = path.read_bytes()[:20]
    Require(len(header) == 20 and header[:4] == b"\x7fELF", "libTXMS.so is not an ELF file")
    Require(header[4] == 2 and header[5] == 1, "libTXMS.so is not ELF64 little-endian")
    elfType, machine = struct.unpack_from("<HH", header, 16)
    Require(elfType == 3, "libTXMS.so is not a shared object")
    Require(machine == elfMachineAarch64, "libTXMS.so is not arm64-v8a")


def VerifyPackage(directory, mode=None, buildId=None, reportSha256=None, sourceSha256=None):
    directory = Path(directory)
    reportPath = directory / "BuildReport.json"
    Require(reportPath.is_file(), "missing BuildReport.json")
    if reportSha256 is not None:
        Require(Sha256(reportPath) == reportSha256, "BuildReport.json checksum differs from the VPS announcement")

    report = json.loads(reportPath.read_text())
    if mode is not None:
        Require(report.get("mode") == mode, f"mode {report.get('mode')!r} != {mode!r}")
    if buildId is not None:
        Require(report.get("buildId") == buildId, f"build id {report.get('buildId')!r} != {buildId!r}")
    if sourceSha256 is not None:
        Require(report.get("sourceSha256") == sourceSha256, "package was built from different source")
    Require(report.get("abi") == "arm64-v8a", "ABI must be arm64-v8a")
    Require(report.get("minApi") == 26, "min API must be 26")
    if report.get("mode") == "production":
        Require(report.get("compileOutCheck") == "passed", "production package without compile-out check")

    for path in directory.rglob("*"):
        Require(not path.is_symlink(), f"symlink in package: {path.relative_to(directory)}")
    actual = {str(path.relative_to(directory)) for path in directory.rglob("*") if path.is_file()}
    actual.discard("BuildReport.json")
    listed = report.get("files", {})
    Require(actual == set(listed), f"file list mismatch: extra={sorted(actual - set(listed))} "
                                   f"missing={sorted(set(listed) - actual)}")
    for name in requiredFiles:
        Require(name in listed, f"required file missing: {name}")
    for name, digest in sorted(listed.items()):
        Require(Sha256(directory / name) == digest, f"checksum mismatch: {name}")

    VerifyElf(directory / "libTXMS.so")
    return report


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("directory")
    parser.add_argument("--mode")
    parser.add_argument("--build-id")
    parser.add_argument("--report-sha256")
    parser.add_argument("--source-sha256")
    arguments = parser.parse_args()
    try:
        report = VerifyPackage(arguments.directory, arguments.mode, arguments.build_id, arguments.report_sha256,
                               arguments.source_sha256)
    except (VerificationError, OSError, ValueError) as error:
        print(f"VERIFY FAIL: {error}", file=sys.stderr)
        return 1
    print(f"VERIFY OK: build={report['buildId']} mode={report['mode']} files={len(report['files'])} "
          f"libTXMS.so sha256={report['files']['libTXMS.so']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

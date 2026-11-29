#!/usr/bin/env python3
"""Tests for the build, verification and integration scripts.

Environment:
  TXMS_TEST_PACKAGE_DEBUG / TXMS_TEST_PACKAGE_PRODUCTION  verified packages (Output/<mode>/<id>)
  TXMS_TEST_REMOTE_CONFIG  Remote.conf of a reachable VPS; enables the round-trip failure test
  TXMS_TEST_READELF        llvm-readelf from the NDK
"""
import hashlib
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

projectRoot = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(projectRoot / "Scripts"))
sys.path.insert(0, str(projectRoot / "Scripts" / "Fixture"))

import InjectInitCall  # noqa: E402
import VerifyPackage  # noqa: E402

debugPackage = os.environ.get("TXMS_TEST_PACKAGE_DEBUG")
productionPackage = os.environ.get("TXMS_TEST_PACKAGE_PRODUCTION")
remoteConfig = os.environ.get("TXMS_TEST_REMOTE_CONFIG")
readelf = os.environ.get("TXMS_TEST_READELF")


def Run(command, **options):
    return subprocess.run(command, capture_output=True, text=True, **options)


class BuildArgumentTests(unittest.TestCase):
    def RunBuild(self, *arguments):
        with tempfile.TemporaryDirectory() as fakeBin:
            marker = Path(fakeBin) / "ssh-called"
            ssh = Path(fakeBin) / "ssh"
            ssh.write_text(f"#!/bin/sh\ntouch '{marker}'\nexit 99\n")
            ssh.chmod(ssh.stat().st_mode | stat.S_IEXEC)
            environment = dict(os.environ, PATH=f"{fakeBin}:{os.environ['PATH']}",
                               TXMS_REMOTE_CONFIG="/nonexistent/Remote.conf")
            result = Run([str(projectRoot / "Scripts/Build.sh"), *arguments], env=environment)
            return result, marker.exists()

    def testInvalidModeStopsBeforeConnecting(self):
        result, sshCalled = self.RunBuild("--mode", "release")
        self.assertEqual(result.returncode, 2)
        self.assertIn("Invalid mode", result.stderr)
        self.assertFalse(sshCalled)

    def testUnknownArgumentIsRejected(self):
        result, sshCalled = self.RunBuild("--production")
        self.assertEqual(result.returncode, 2)
        self.assertFalse(sshCalled)

    def testMissingModeValue(self):
        result, sshCalled = self.RunBuild("--mode")
        self.assertEqual(result.returncode, 2)
        self.assertFalse(sshCalled)

    def testHelp(self):
        result, sshCalled = self.RunBuild("--help")
        self.assertEqual(result.returncode, 0)
        self.assertIn("debug-online", result.stdout)
        self.assertFalse(sshCalled)


@unittest.skipUnless(debugPackage, "TXMS_TEST_PACKAGE_DEBUG not set")
class VerifyPackageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.package = Path(self.temporary.name) / "Package"
        shutil.copytree(debugPackage, self.package)
        self.report = json.loads((self.package / "BuildReport.json").read_text())

    def tearDown(self):
        self.temporary.cleanup()

    def Verify(self, **options):
        return VerifyPackage.VerifyPackage(self.package, **options)

    def RewriteReport(self):
        (self.package / "BuildReport.json").write_text(json.dumps(self.report, indent=2, sort_keys=True) + "\n")

    def testOriginalPackageVerifies(self):
        reportSha = hashlib.sha256((self.package / "BuildReport.json").read_bytes()).hexdigest()
        self.Verify(mode=self.report["mode"], buildId=self.report["buildId"], reportSha256=reportSha,
                    sourceSha256=self.report["sourceSha256"])

    def testTamperedLibraryFails(self):
        with open(self.package / "libTXMS.so", "r+b") as library:
            library.seek(4096)
            byte = library.read(1)
            library.seek(4096)
            library.write(bytes([byte[0] ^ 0xFF]))
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "checksum mismatch: libTXMS.so"):
            self.Verify()

    def testExtraFileFails(self):
        (self.package / "smali" / "Extra.smali").write_text(".class LExtra;\n")
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "file list mismatch"):
            self.Verify()

    def testMissingFileFails(self):
        (self.package / "Integration" / "InitCall.smali").unlink()
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "file list mismatch"):
            self.Verify()

    def testSymlinkFails(self):
        (self.package / "Link").symlink_to("libTXMS.so")
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "symlink"):
            self.Verify()

    def testWrongModeFails(self):
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "mode"):
            self.Verify(mode="production")

    def testWrongBuildIdFails(self):
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "build id"):
            self.Verify(buildId="20000101T000000Z-00000000")

    def testAnnouncedReportChecksumMismatchFails(self):
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "announcement"):
            self.Verify(reportSha256="0" * 64)

    def testDifferentSourceFails(self):
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "different source"):
            self.Verify(sourceSha256="1" * 64)

    def testNonArm64LibraryFails(self):
        library = self.package / "libTXMS.so"
        data = bytearray(library.read_bytes())
        data[18:20] = (62).to_bytes(2, "little")
        library.write_bytes(bytes(data))
        self.report["files"]["libTXMS.so"] = hashlib.sha256(bytes(data)).hexdigest()
        self.RewriteReport()
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "arm64"):
            self.Verify()

    def testProductionWithoutCompileOutCheckFails(self):
        self.report["mode"] = "production"
        self.RewriteReport()
        with self.assertRaisesRegex(VerifyPackage.VerificationError, "compile-out"):
            self.Verify()


@unittest.skipUnless(debugPackage and productionPackage and readelf, "packages or readelf not set")
class CompileOutTests(unittest.TestCase):
    def Check(self, mode, package):
        return Run([sys.executable, str(projectRoot / "Scripts/CheckCompileOut.py"), "--mode", mode, "--library",
                    str(Path(package) / "libTXMS.so"), "--readelf", readelf])

    def testProductionArtifactPasses(self):
        result = self.Check("production", productionPackage)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("exports=['JNI_OnLoad']", result.stdout)

    def testDebugArtifactFailsProductionRules(self):
        result = self.Check("production", debugPackage)
        self.assertEqual(result.returncode, 1)
        self.assertIn("debug markers present", result.stderr)
        self.assertIn("links liblog.so", result.stderr)

    def testDebugArtifactCarriesMarkers(self):
        self.assertEqual(self.Check("debug-online", debugPackage).returncode, 0)


class DebugApiGuardTests(unittest.TestCase):
    """An unguarded Debug API call in Main.cpp must break the Production build (Part 18)."""

    snippet = ('#include "Source/Adapter/Adapter.hpp"\n'
               "void TXMS::Adapter::Declare(Declaration &declaration)\n"
               "{\n    declaration.adapterName = \"Probe\";\n"
               "    TXMS::Debug::Write(\"unguarded %d\", 1);\n}\n")

    def CompileProbe(self, mode):
        with tempfile.TemporaryDirectory() as directory:
            configure = Run(["cmake", "-S", str(projectRoot), "-B", directory, "-DTXMS_HOST_TESTS=ON",
                             f"-DTXMS_BUILD_MODE={mode}"])
            self.assertEqual(configure.returncode, 0, configure.stderr)
            probe = Path(directory) / "Probe.cpp"
            probe.write_text(self.snippet)
            return Run(["c++", "-std=c++17", "-fsyntax-only", "-I", str(projectRoot), "-I",
                        str(Path(directory) / "Generated"), str(probe)])

    def testUnguardedDebugCallFailsInProduction(self):
        result = self.CompileProbe("production")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Write", result.stderr)

    def testUnguardedDebugCallCompilesInDebug(self):
        self.assertEqual(self.CompileProbe("debug-online").returncode, 0)

    def testShippedMainCompilesInProduction(self):
        with tempfile.TemporaryDirectory() as directory:
            Run(["cmake", "-S", str(projectRoot), "-B", directory, "-DTXMS_HOST_TESTS=ON",
                 "-DTXMS_BUILD_MODE=production"])
            result = Run(["c++", "-std=c++17", "-fsyntax-only", "-I", str(Path(directory) / "Generated"),
                          str(projectRoot / "Main.cpp")])
            self.assertEqual(result.returncode, 0, result.stderr)


class InjectInitCallTests(unittest.TestCase):
    template = "    invoke-static {{CONTEXT}}, LTXMS/Bridge/NativeBridge;->Initialize(Landroid/content/Context;)V"
    smali = """.class public final LGame/App;
.super Landroid/app/Application;

.method public onCreate()V
    .locals 0

    invoke-super {p0}, Landroid/app/Application;->onCreate()V

    return-void
.end method

.method public static helper()V
    .locals 0
    return-void
.end method
"""

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        (self.root / "Game").mkdir()
        self.file = self.root / "Game" / "App.smali"
        self.file.write_text(self.smali)

    def tearDown(self):
        self.temporary.cleanup()

    def testInjectsAfterSuperCall(self):
        InjectInitCall.Inject(self.root, "LGame/App;->onCreate()V", self.template)
        lines = self.file.read_text().splitlines()
        superIndex = next(i for i, line in enumerate(lines) if "invoke-super" in line)
        self.assertIn("NativeBridge;->Initialize", lines[superIndex + 2])
        self.assertIn("{p0}", lines[superIndex + 2])

    def testSecondInjectionIsRefused(self):
        InjectInitCall.Inject(self.root, "LGame/App;->onCreate()V", self.template)
        with self.assertRaisesRegex(ValueError, "already present"):
            InjectInitCall.Inject(self.root, "LGame/App;->onCreate()V", self.template)

    def testStaticMethodIsRefused(self):
        with self.assertRaisesRegex(ValueError, "static"):
            InjectInitCall.Inject(self.root, "LGame/App;->helper()V", self.template)

    def testMissingMethodIsRefused(self):
        with self.assertRaisesRegex(ValueError, "not found"):
            InjectInitCall.Inject(self.root, "LGame/App;->onResume()V", self.template)

    def testPackagedTemplateParses(self):
        line = InjectInitCall.ReadTemplate(projectRoot / "Bridge/Integration/InitCall.smali")
        self.assertIn("{CONTEXT}", line)


@unittest.skipUnless(remoteConfig and debugPackage, "TXMS_TEST_REMOTE_CONFIG not set")
class RemoteFailureTests(unittest.TestCase):
    """A failing VPS build must leave previously published packages untouched (Part 19)."""

    def testCompileErrorKeepsPreviousPackage(self):
        with tempfile.TemporaryDirectory() as directory:
            copy = Path(directory) / "Project"
            ignore = shutil.ignore_patterns("Output", ".git", "__pycache__")
            shutil.copytree(projectRoot, copy, ignore=ignore)
            previous = copy / "Output" / "debug-online" / Path(debugPackage).name
            shutil.copytree(debugPackage, previous)
            (copy / "Output" / "debug-online" / "Latest").write_text(Path(debugPackage).name + "\n")
            before = {path: path.read_bytes() for path in previous.rglob("*") if path.is_file()}
            mainFile = copy / "Main.cpp"
            mainFile.write_text(mainFile.read_text() + "\nthis is not C++;\n")

            result = Run([str(copy / "Scripts/Build.sh"), "--mode", "debug-online"],
                         env=dict(os.environ, TXMS_REMOTE_CONFIG=remoteConfig))
            self.assertEqual(result.returncode, 30, result.stdout + result.stderr)
            self.assertIn("FAILED phase=remote-build", result.stdout + result.stderr)
            after = {path: path.read_bytes() for path in previous.rglob("*") if path.is_file()}
            self.assertEqual(before, after)
            self.assertEqual((copy / "Output" / "debug-online" / "Latest").read_text().strip(),
                             Path(debugPackage).name)
            published = sorted(p.name for p in (copy / "Output" / "debug-online").iterdir())
            self.assertEqual(published, sorted([Path(debugPackage).name, "Latest"]))
            self.assertFalse(list((copy / "Output").glob(".Staging-*")))


if __name__ == "__main__":
    unittest.main(verbosity=2)

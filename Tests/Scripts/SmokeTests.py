#!/usr/bin/env python3
"""Host checks for strict API 26 and optional API 26+ happy smoke selection."""
import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

projectRoot = Path(__file__).resolve().parents[2]
runner = projectRoot / "Scripts/Fixture/RunDemo.sh"


class SmokeDeviceTests(unittest.TestCase):
    def RunDemo(self, *arguments, abi="arm64-v8a", sdk="28"):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            calls = root / "Calls.txt"
            fakeAdb = root / "adb"
            fakeAdb.write_text(
                "#!/usr/bin/env python3\n"
                "import os, sys\n"
                "from pathlib import Path\n"
                "with Path(os.environ['TXMS_TEST_ADB_CALLS']).open('a') as output:\n"
                "    output.write(' '.join(sys.argv[1:]) + '\\n')\n"
                "values = {'ro.product.cpu.abi': os.environ['TXMS_TEST_ABI'],\n"
                "          'ro.build.version.sdk': os.environ['TXMS_TEST_SDK'],\n"
                "          'ro.build.fingerprint': 'fixture-device'}\n"
                "if len(sys.argv) == 4 and sys.argv[1:3] == ['shell', 'getprop']:\n"
                "    print(values[sys.argv[3]])\n"
                "else:\n"
                "    raise SystemExit('unexpected mutating adb command')\n")
            fakeAdb.chmod(0o700)
            package = root / "Package"
            package.mkdir()
            (package / "BuildReport.json").write_text(json.dumps({
                "mode": "debug-local", "buildId": "fixture", "bootstrapDeadlineMs": 30000}))
            arguments = [str(package) if item == "{package}" else item for item in arguments]
            result = subprocess.run(
                ["bash", str(runner), *arguments], capture_output=True, text=True, timeout=10,
                env=dict(os.environ, ADB=str(fakeAdb), TXMS_TEST_ADB_CALLS=str(calls),
                         TXMS_TEST_ABI=abi, TXMS_TEST_SDK=sdk))
            seen = calls.read_text().splitlines() if calls.exists() else []
            return result, seen

    def AssertReadOnly(self, calls):
        self.assertEqual(calls, [
            "shell getprop ro.product.cpu.abi",
            "shell getprop ro.build.version.sdk",
            "shell getprop ro.build.fingerprint",
        ])

    def testSmokeAcceptsNewerArm64WithoutPackage(self):
        result, calls = self.RunDemo("--smoke", "--check-device", sdk="35")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("SMOKE: happy scenario only", result.stdout)
        self.assertIn("DEVICE CHECK PASS", result.stdout)
        self.AssertReadOnly(calls)

    def testSmokeAcceptsApi26(self):
        result, calls = self.RunDemo("--smoke", "--check-device", sdk="26")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.AssertReadOnly(calls)

    def testStrictDefaultKeepsApi26Requirement(self):
        result, calls = self.RunDemo("--check-device", sdk="28")
        self.assertEqual(result.returncode, 2)
        self.assertIn("Strict demo requires", result.stderr)
        self.AssertReadOnly(calls)

    def testStrictHappyAlsoKeepsApi26Requirement(self):
        result, calls = self.RunDemo("--scenario", "happy", "--check-device", sdk="28")
        self.assertEqual(result.returncode, 2)
        self.AssertReadOnly(calls)

    def testStrictAcceptsApi26(self):
        result, calls = self.RunDemo("--check-device", sdk="26")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn("SMOKE:", result.stdout)
        self.AssertReadOnly(calls)

    def testSmokeRejectsApi25(self):
        result, calls = self.RunDemo("--smoke", "--check-device", sdk="25")
        self.assertEqual(result.returncode, 2)
        self.assertIn("API 26 or newer", result.stderr)
        self.AssertReadOnly(calls)

    def testSmokeRejectsX86(self):
        result, calls = self.RunDemo("--smoke", "--check-device", abi="x86_64")
        self.assertEqual(result.returncode, 2)
        self.AssertReadOnly(calls)

    def testMalformedSdkIsRejected(self):
        result, calls = self.RunDemo("--smoke", "--check-device", sdk="not-a-number")
        self.assertEqual(result.returncode, 2)
        self.AssertReadOnly(calls)

    def testSmokeRejectsOtherScenariosBeforeAdb(self):
        result, calls = self.RunDemo("--smoke", "--scenario", "all", "--check-device")
        self.assertEqual(result.returncode, 2)
        self.assertIn("only --scenario happy", result.stderr)
        self.assertFalse(calls)

    def testRunStillRequiresPackageBeforeAdb(self):
        result, calls = self.RunDemo("--smoke")
        self.assertEqual(result.returncode, 2)
        self.assertIn("Missing --package", result.stderr)
        self.assertFalse(calls)

    def testLocalPackageIsRejectedBeforeInstallation(self):
        result, calls = self.RunDemo("--package", "{package}", "--smoke")
        self.assertEqual(result.returncode, 2)
        self.assertIn("debug-online or production", result.stderr)
        self.AssertReadOnly(calls)

    def testMissingArgumentValue(self):
        result, calls = self.RunDemo("--scenario")
        self.assertEqual(result.returncode, 2)
        self.assertIn("Missing value", result.stderr)
        self.assertFalse(calls)

    def testHelpDoesNotNeedAdb(self):
        result, calls = self.RunDemo("--help")
        self.assertEqual(result.returncode, 0)
        self.assertIn("--smoke", result.stdout)
        self.assertFalse(calls)


if __name__ == "__main__":
    unittest.main(verbosity=2)

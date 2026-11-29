#!/usr/bin/env python3
"""Exercise the real Java Binder bridge against deterministic SDK/AIDL test doubles.

Only the three JNI forwarding declarations are replaced in a temporary source copy.
This tests connection ownership and callback ordering; Android Binder/device testing
remains a separate acceptance step.
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

projectRoot = Path(__file__).resolve().parents[2]

stubs = {
    "android/content/Context.java": """package android.content;
public class Context {
    public android.content.pm.PackageManager getPackageManager() {
        return new android.content.pm.PackageManager();
    }
    public boolean bindService(Intent intent, ServiceConnection connection, int flags) { return true; }
    public static final int BIND_AUTO_CREATE = 1;
}""",
    "android/content/ComponentName.java": """package android.content;
public class ComponentName {
    private final String packageName;
    public ComponentName(String packageName, String service) { this.packageName = packageName; }
    public String getPackageName() { return packageName; }
}""",
    "android/content/Intent.java": """package android.content;
public class Intent { public void setComponent(ComponentName name) {} }""",
    "android/content/ServiceConnection.java": """package android.content;
public interface ServiceConnection {
    void onServiceConnected(ComponentName name, android.os.IBinder binder);
    void onServiceDisconnected(ComponentName name);
}""",
    "android/content/pm/PackageManager.java": """package android.content.pm;
public class PackageManager {
    public static final int GET_SIGNING_CERTIFICATES = 1, GET_SIGNATURES = 2;
    public static class NameNotFoundException extends Exception {}
    public ApplicationInfo getApplicationInfo(String name, int flags) throws NameNotFoundException {
        return new ApplicationInfo();
    }
    public PackageInfo getPackageInfo(String name, int flags) throws NameNotFoundException {
        return new PackageInfo();
    }
}""",
    "android/content/pm/ApplicationInfo.java": """package android.content.pm;
public class ApplicationInfo { public int uid = 7; }""",
    "android/content/pm/PackageInfo.java": """package android.content.pm;
public class PackageInfo {
    public Signature[] signatures = {new Signature()};
    public SigningInfo signingInfo = new SigningInfo();
}""",
    "android/content/pm/Signature.java": """package android.content.pm;
public class Signature { public byte[] toByteArray() { return new byte[] {1}; } }""",
    "android/content/pm/SigningInfo.java": """package android.content.pm;
public class SigningInfo {
    public boolean hasMultipleSigners() { return false; }
    public Signature[] getApkContentsSigners() { return new Signature[] {new Signature()}; }
    public Signature[] getSigningCertificateHistory() { return getApkContentsSigners(); }
}""",
    "android/os/Build.java": """package android.os;
public class Build { public static class VERSION { public static int SDK_INT = 26; } }""",
    "android/os/Binder.java": """package android.os;
public class Binder {
    public static int callingUid = 7;
    public static int getCallingUid() { return callingUid; }
}""",
    "android/os/RemoteException.java": """package android.os;
public class RemoteException extends Exception {}""",
    "android/os/IBinder.java": """package android.os;
public interface IBinder {
    interface DeathRecipient { void binderDied(); }
    void linkToDeath(DeathRecipient recipient, int flags) throws RemoteException;
    boolean unlinkToDeath(DeathRecipient recipient, int flags);
}""",
    "TXMS/IPC/IClientCallback.java": """package TXMS.IPC;
public interface IClientCallback {
    void OnManagerEvent(int eventType, long value);
    abstract class Stub implements IClientCallback {}
}""",
    "TXMS/IPC/IManagerService.java": """package TXMS.IPC;
public interface IManagerService {
    int Handshake(int protocol, String packageName, String versionName, long versionCode,
                  IClientCallback callback) throws android.os.RemoteException;
    class Stub {
        public static IManagerService asInterface(android.os.IBinder binder) {
            return (IManagerService) binder;
        }
    }
}""",
    "TXMS/Bridge/BridgeProbe.java": """package TXMS.Bridge;
import java.util.ArrayList;
import java.util.List;
public class BridgeProbe {
    static final List<String> events = new ArrayList<>();
    static void Check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message + ": " + events);
    }
    static final class TestBinder implements android.os.IBinder, TXMS.IPC.IManagerService {
        DeathRecipient recipient;
        TXMS.IPC.IClientCallback callback;
        boolean failLink;
        public void linkToDeath(DeathRecipient value, int flags) throws android.os.RemoteException {
            if (failLink) throw new android.os.RemoteException();
            recipient = value;
        }
        public boolean unlinkToDeath(DeathRecipient value, int flags) {
            Check(value == recipient, "unlinked a different connection's recipient");
            return true;
        }
        public int Handshake(int protocol, String packageName, String versionName, long versionCode,
                             TXMS.IPC.IClientCallback value) {
            callback = value;
            return protocol;
        }
    }
    public static void main(String[] arguments) throws Exception {
        ManagerConnection.Bind(new android.content.Context(), "manager", "service");
        java.lang.reflect.Field instance = ManagerConnection.class.getDeclaredField("instance_");
        instance.setAccessible(true);
        ManagerConnection connection = (ManagerConnection) instance.get(null);
        android.content.ComponentName name = new android.content.ComponentName("manager", "service");
        TestBinder first = new TestBinder();
        connection.onServiceConnected(name, first);
        Check(ManagerConnection.Handshake(1, 1, "game", "1", 1) == 1, "first handshake failed");
        TestBinder second = new TestBinder();
        connection.onServiceConnected(name, second);
        Check(ManagerConnection.Handshake(2, 1, "game", "1", 1) == 1, "second handshake failed");
        events.clear();
        switch (arguments[0]) {
        case "stale-callback":
            first.callback.OnManagerEvent(1, 10);
            Check(events.isEmpty(), "stale callback was forwarded");
            break;
        case "stale-death":
            // Delivery already queued before unlinkToDeath can run after reconnect.
            first.recipient.binderDied();
            Check(events.isEmpty(), "old death notification disconnected new binder");
            Check(ManagerConnection.Handshake(2, 1, "game", "1", 1) == 1, "new binder lost");
            break;
        case "current-callback":
            second.callback.OnManagerEvent(1, 20);
            Check(events.equals(java.util.Arrays.asList("event:2:1:20")), "current callback missing");
            break;
        case "wrong-uid":
            android.os.Binder.callingUid = 99;
            second.callback.OnManagerEvent(1, 20);
            Check(events.isEmpty(), "wrong caller UID accepted");
            break;
        case "disconnected-callback":
            TXMS.IPC.IClientCallback callback = second.callback;
            connection.onServiceDisconnected(name);
            events.clear();
            callback.OnManagerEvent(1, 20);
            Check(events.isEmpty(), "disconnected callback accepted");
            break;
        case "link-failure":
            TestBinder dead = new TestBinder();
            dead.failLink = true;
            connection.onServiceConnected(name, dead);
            Check(events.equals(java.util.Arrays.asList("connected:3", "disconnected:3")),
                  "dead binder was not reported in connection order");
            Check(ManagerConnection.Handshake(3, 1, "game", "1", 1) == Integer.MIN_VALUE,
                  "dead binder remains available");
            break;
        default:
            throw new AssertionError("unknown test");
        }
        System.out.println("PASS " + arguments[0]);
    }
}""",
}


@unittest.skipUnless(shutil.which("java"), "Java runtime unavailable")
class BridgeGenerationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.root = Path(cls.temporary.name)
        source = (projectRoot / "Bridge/Java/TXMS/Bridge/ManagerConnection.java").read_text()
        replacements = {
            "NativeOnManagerConnected": (
                'private static void NativeOnManagerConnected(int generation, String packageName, '
                'String[] certificateDigests) { BridgeProbe.events.add("connected:" + generation); }'),
            "NativeOnManagerDisconnected": (
                'private static void NativeOnManagerDisconnected(int generation) '
                '{ BridgeProbe.events.add("disconnected:" + generation); }'),
            "NativeOnManagerEvent": (
                'private static void NativeOnManagerEvent(int generation, int eventType, long value) '
                '{ BridgeProbe.events.add("event:" + generation + ":" + eventType + ":" + value); }'),
        }
        for method, replacement in replacements.items():
            source, count = re.subn(
                r"private static native void " + method + r"\([^;]*\);", replacement, source)
            if count != 1:
                raise AssertionError("JNI forwarding declaration not found: " + method)
        sources = dict(stubs, **{"TXMS/Bridge/ManagerConnection.java": source})
        files = []
        for name, text in sources.items():
            path = cls.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            files.append(str(path))
        classes = cls.root / "Classes"
        classes.mkdir()
        javac = shutil.which("javac")
        compiler = [javac] if javac else ["java", "-m", "jdk.compiler/com.sun.tools.javac.Main"]
        language = ["--release", "8"] if javac else ["-source", "8", "-target", "8", "-Xlint:-options"]
        result = subprocess.run(
            compiler + language + ["-d", str(classes), *files],
            capture_output=True, text=True, timeout=60)
        if result.returncode != 0:
            raise AssertionError("bridge test compile failed:\n" + result.stdout + result.stderr)
        cls.classes = classes

    def CheckScenario(self, scenario):
        result = subprocess.run(
            ["java", "-cp", str(self.classes), "TXMS.Bridge.BridgeProbe", scenario],
            capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def testStaleCallbackCannotBecomeCurrent(self):
        self.CheckScenario("stale-callback")

    def testStaleDeathCannotDisconnectNewBinder(self):
        self.CheckScenario("stale-death")

    def testCurrentCallbackIsForwarded(self):
        self.CheckScenario("current-callback")

    def testWrongCallerUidIsRejected(self):
        self.CheckScenario("wrong-uid")

    def testDisconnectedCallbackIsRejected(self):
        self.CheckScenario("disconnected-callback")

    def testAlreadyDeadBinderIsReportedImmediately(self):
        self.CheckScenario("link-failure")


if __name__ == "__main__":
    unittest.main(verbosity=2)

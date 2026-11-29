package TXMS.Fixture.Manager;

import android.app.Service;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.os.Binder;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Process;
import android.os.RemoteException;
import android.util.Log;

import java.security.MessageDigest;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;

import TXMS.IPC.IClientCallback;
import TXMS.IPC.IManagerService;

/**
 * Fixture Manager for stage A. Verifies the caller UID, package and signing certificate,
 * answers the protocol handshake and proves the callback path with one oneway event.
 * Every decision is logged under TXMS.FixtureManager for the demo script.
 */
public final class ManagerService extends Service
{
    private static final String tag = "TXMS.FixtureManager";
    private static final int protocolVersion = 1;
    private static final int rejectedCaller = -1;
    private static final int eventHandshakeAccepted = 1;
    private static final String allowedPackage = "TXMS.Fixture.Game";
    // SHA-256 of Fixture/Keys/FixtureGame.p12 certificate (test-only key).
    private static final String allowedCertificateSha256 =
        "d6a50259554c264feec75cdd2be6fb97d678e8f0be98932e31892612672a7beb";

    private final Map<Integer, Integer> handshakeCountByPid = new HashMap<>();
    private Handler callbackHandler;

    @Override
    public void onCreate()
    {
        super.onCreate();
        HandlerThread thread = new HandlerThread("ManagerCallbacks");
        thread.start();
        callbackHandler = new Handler(thread.getLooper());
        Log.i(tag, "service created servicePid=" + Process.myPid() + " serviceUid=" + Process.myUid());
    }

    @Override
    public IBinder onBind(Intent intent)
    {
        return binder;
    }

    // Static nested on purpose: javac 21 emits MethodParameters for the hidden outer-instance
    // parameter of inner classes, which d8 8.2 cannot read.
    private static final class ManagerBinder extends IManagerService.Stub
    {
        private final ManagerService service;

        ManagerBinder(ManagerService service)
        {
            this.service = service;
        }

        @Override
        public int Handshake(int clientProtocol, String packageName, String versionName, long versionCode,
                             IClientCallback callback)
        {
            int callerUid = Binder.getCallingUid();
            int callerPid = Binder.getCallingPid();
            String decision = service.CheckCaller(callerUid, packageName);
            int count;
            synchronized (service.handshakeCountByPid)
            {
                count = service.handshakeCountByPid.getOrDefault(callerPid, 0) + 1;
                service.handshakeCountByPid.put(callerPid, count);
            }
            Log.i(tag, "handshake callerPid=" + callerPid + " callerUid=" + callerUid + " servicePid=" + Process.myPid()
                           + " package=" + packageName + " versionName=" + versionName + " versionCode=" + versionCode
                           + " clientProtocol=" + clientProtocol + " count=" + count + " decision=" + decision);
            if (!decision.equals("accepted"))
                return rejectedCaller;

            long sessionValue = (((long) callerPid) << 32) | count;
            service.callbackHandler.post(new CallbackDelivery(callback, callerPid, sessionValue));
            return protocolVersion;
        }
    }

    private final ManagerBinder binder = new ManagerBinder(this);

    private static final class CallbackDelivery implements Runnable
    {
        private final IClientCallback callback;
        private final int callerPid;
        private final long sessionValue;

        CallbackDelivery(IClientCallback callback, int callerPid, long sessionValue)
        {
            this.callback = callback;
            this.callerPid = callerPid;
            this.sessionValue = sessionValue;
        }

        @Override
        public void run()
        {
            try
            {
                callback.OnManagerEvent(eventHandshakeAccepted, sessionValue);
                Log.i(tag, "callback delivered callerPid=" + callerPid + " value=" + sessionValue);
            }
            catch (RemoteException error)
            {
                Log.i(tag, "callback failed callerPid=" + callerPid + " error=" + error);
            }
        }
    }

    @SuppressWarnings("deprecation")
    private String CheckCaller(int callerUid, String claimedPackage)
    {
        PackageManager packageManager = getPackageManager();
        String[] packages = packageManager.getPackagesForUid(callerUid);
        if (packages == null || !Arrays.asList(packages).contains(claimedPackage))
            return "package-uid-mismatch";
        if (!allowedPackage.equals(claimedPackage))
            return "package-not-allowed";
        try
        {
            Signature[] signers = packageManager.getPackageInfo(claimedPackage, PackageManager.GET_SIGNATURES).signatures;
            if (signers == null || signers.length != 1)
                return "signer-count";
            byte[] digest = MessageDigest.getInstance("SHA-256").digest(signers[0].toByteArray());
            StringBuilder hex = new StringBuilder();
            for (byte value : digest)
                hex.append(String.format("%02x", value & 0xff));
            return allowedCertificateSha256.equals(hex.toString()) ? "accepted" : "certificate-mismatch";
        }
        catch (Exception error)
        {
            return "certificate-unreadable";
        }
    }
}

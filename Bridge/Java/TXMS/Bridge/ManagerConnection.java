package TXMS.Bridge;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;
import android.os.RemoteException;

import java.security.MessageDigest;

import TXMS.IPC.IClientCallback;
import TXMS.IPC.IManagerService;

/**
 * Binder transport for Native. Owns the SDK Binder objects and forwards facts to Native;
 * trust and protocol decisions are made in Native.
 *
 * Threading: ServiceConnection callbacks run on the main thread, Handshake runs on the
 * Native bootstrap worker, IClientCallback runs on Binder threads. Shared fields are guarded
 * by the class lock.
 */
public final class ManagerConnection implements ServiceConnection, IBinder.DeathRecipient
{
    // Must equal TXMS::handshakeTransportFailure.
    private static final int transportFailure = Integer.MIN_VALUE;

    private static final Object lock = new Object();
    private static ManagerConnection instance;

    private final Context context;
    private final String managerPackage;
    private int generation;
    private int managerUid = -1;
    private IBinder binder;
    private IManagerService service;
    private final ClientCallback callback = new ClientCallback();

    private ManagerConnection(Context context, String managerPackage)
    {
        this.context = context;
        this.managerPackage = managerPackage;
    }

    static boolean Bind(Context context, String managerPackage, String serviceClass)
    {
        synchronized (lock)
        {
            if (instance == null)
                instance = new ManagerConnection(context, managerPackage);
        }
        Intent intent = new Intent();
        intent.setComponent(new ComponentName(managerPackage, serviceClass));
        try
        {
            return context.bindService(intent, instance, Context.BIND_AUTO_CREATE);
        }
        catch (RuntimeException error)
        {
            return false;
        }
    }

    static int Handshake(int generation, int protocolVersion, String packageName, String versionName,
                         long versionCode)
    {
        IManagerService target;
        ClientCallback clientCallback;
        synchronized (lock)
        {
            if (instance == null || instance.generation != generation || instance.service == null)
                return transportFailure;
            target = instance.service;
            clientCallback = instance.callback;
        }
        try
        {
            return target.Handshake(protocolVersion, packageName, versionName, versionCode, clientCallback);
        }
        catch (RemoteException | RuntimeException error)
        {
            return transportFailure;
        }
    }

    @Override
    public void onServiceConnected(ComponentName name, IBinder connectedBinder)
    {
        String[] digests = ReadSignerDigests(name.getPackageName());
        int uid = ReadUid(name.getPackageName());
        int connectedGeneration;
        synchronized (lock)
        {
            ReleaseBinderLocked();
            generation++;
            connectedGeneration = generation;
            managerUid = uid;
            binder = connectedBinder;
            service = IManagerService.Stub.asInterface(connectedBinder);
            try
            {
                connectedBinder.linkToDeath(this, 0);
            }
            catch (RemoteException error)
            {
                // Already dead: onServiceDisconnected follows and reports the transport loss.
            }
        }
        NativeOnManagerConnected(connectedGeneration, name.getPackageName(), digests);
    }

    @Override
    public void onServiceDisconnected(ComponentName name)
    {
        ReportTransportLost();
    }

    @Override
    public void binderDied()
    {
        ReportTransportLost();
    }

    private void ReportTransportLost()
    {
        int lostGeneration;
        synchronized (lock)
        {
            if (service == null)
                return;
            ReleaseBinderLocked();
            lostGeneration = generation;
        }
        NativeOnManagerDisconnected(lostGeneration);
    }

    private void ReleaseBinderLocked()
    {
        if (binder != null)
            binder.unlinkToDeath(this, 0);
        binder = null;
        service = null;
        managerUid = -1;
    }

    private int ReadUid(String packageName)
    {
        try
        {
            return context.getPackageManager().getApplicationInfo(packageName, 0).uid;
        }
        catch (PackageManager.NameNotFoundException error)
        {
            return -1;
        }
    }

    @SuppressWarnings("deprecation")
    private String[] ReadSignerDigests(String packageName)
    {
        try
        {
            PackageManager packageManager = context.getPackageManager();
            Signature[] signers;
            if (Build.VERSION.SDK_INT >= 28)
            {
                PackageInfo info = packageManager.getPackageInfo(packageName, PackageManager.GET_SIGNING_CERTIFICATES);
                if (info.signingInfo == null)
                    return new String[0];
                signers = info.signingInfo.hasMultipleSigners() ? info.signingInfo.getApkContentsSigners()
                                                                : info.signingInfo.getSigningCertificateHistory();
                // Only the current certificate is pinned; rotation history is a later policy decision.
                if (!info.signingInfo.hasMultipleSigners() && signers != null && signers.length > 0)
                    signers = new Signature[] {signers[signers.length - 1]};
            }
            else
            {
                signers = packageManager.getPackageInfo(packageName, PackageManager.GET_SIGNATURES).signatures;
            }
            if (signers == null)
                return new String[0];
            String[] digests = new String[signers.length];
            for (int index = 0; index < signers.length; ++index)
                digests[index] = Sha256Hex(signers[index].toByteArray());
            return digests;
        }
        catch (Exception error)
        {
            return new String[0];
        }
    }

    private static String Sha256Hex(byte[] data) throws Exception
    {
        byte[] digest = MessageDigest.getInstance("SHA-256").digest(data);
        StringBuilder text = new StringBuilder(digest.length * 2);
        for (byte value : digest)
            text.append(String.format("%02x", value & 0xff));
        return text.toString();
    }

    private static final class ClientCallback extends IClientCallback.Stub
    {
        @Override
        public void OnManagerEvent(int eventType, long value)
        {
            int callerUid = Binder.getCallingUid();
            int currentGeneration;
            synchronized (lock)
            {
                if (instance == null || instance.managerUid < 0 || callerUid != instance.managerUid)
                    return;
                currentGeneration = instance.generation;
            }
            NativeOnManagerEvent(currentGeneration, eventType, value);
        }
    }

    private static native void NativeOnManagerConnected(int generation, String packageName, String[] certificateDigests);

    private static native void NativeOnManagerDisconnected(int generation);

    private static native void NativeOnManagerEvent(int generation, int eventType, long value);
}

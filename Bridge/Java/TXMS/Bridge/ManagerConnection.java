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
 * by lock_.
 */
public final class ManagerConnection implements ServiceConnection
{
    // Must equal TXMS::handshakeTransportFailure.
    private static final int transportFailure = Integer.MIN_VALUE;

    private static final Object lock_ = new Object();
    private static ManagerConnection instance_;

    private final Context context_;
    private int generation_;
    private int managerUid_ = -1;
    private IBinder binder_;
    private IManagerService service_;
    private ClientCallback callback_;
    private IBinder.DeathRecipient deathRecipient_;

    private ManagerConnection(Context context)
    {
        context_ = context;
    }

    static boolean Bind(Context context, String managerPackage, String serviceClass)
    {
        synchronized (lock_)
        {
            if (instance_ == null)
                instance_ = new ManagerConnection(context);
        }
        Intent intent = new Intent();
        intent.setComponent(new ComponentName(managerPackage, serviceClass));
        try
        {
            return context.bindService(intent, instance_, Context.BIND_AUTO_CREATE);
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
        synchronized (lock_)
        {
            if (instance_ == null || instance_.generation_ != generation || instance_.service_ == null)
                return transportFailure;
            target = instance_.service_;
            clientCallback = instance_.callback_;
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
        synchronized (lock_)
        {
            ReleaseBinderLocked();
            generation_++;
            final int connectedGeneration = generation_;
            managerUid_ = uid;
            binder_ = connectedBinder;
            service_ = IManagerService.Stub.asInterface(connectedBinder);
            callback_ = new ClientCallback(this, connectedGeneration, uid);
            IBinder.DeathRecipient recipient = new ConnectionDeathRecipient(this, connectedGeneration);

            // Publish connection and loss in order, including a binder that dies during linkToDeath.
            NativeOnManagerConnected(connectedGeneration, name.getPackageName(), digests);
            try
            {
                connectedBinder.linkToDeath(recipient, 0);
                deathRecipient_ = recipient;
            }
            catch (RemoteException error)
            {
                ReportTransportLost(connectedGeneration);
            }
        }
    }

    @Override
    public void onServiceDisconnected(ComponentName name)
    {
        synchronized (lock_)
        {
            ReportTransportLost(generation_);
        }
    }

    private void ReportTransportLost(int generation)
    {
        synchronized (lock_)
        {
            if (generation != generation_ || service_ == null)
                return;
            ReleaseBinderLocked();
            NativeOnManagerDisconnected(generation);
        }
    }

    private void ReleaseBinderLocked()
    {
        if (binder_ != null && deathRecipient_ != null)
            binder_.unlinkToDeath(deathRecipient_, 0);
        binder_ = null;
        service_ = null;
        callback_ = null;
        deathRecipient_ = null;
        managerUid_ = -1;
    }

    private int ReadUid(String packageName)
    {
        try
        {
            return context_.getPackageManager().getApplicationInfo(packageName, 0).uid;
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
            PackageManager packageManager = context_.getPackageManager();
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

    private static final class ConnectionDeathRecipient implements IBinder.DeathRecipient
    {
        private final ManagerConnection connection_;
        private final int generation_;

        ConnectionDeathRecipient(ManagerConnection connection, int generation)
        {
            connection_ = connection;
            generation_ = generation;
        }

        @Override
        public void binderDied()
        {
            connection_.ReportTransportLost(generation_);
        }
    }

    private static final class ClientCallback extends IClientCallback.Stub
    {
        private final ManagerConnection connection_;
        private final int generation_;
        private final int managerUid_;

        ClientCallback(ManagerConnection connection, int generation, int managerUid)
        {
            connection_ = connection;
            generation_ = generation;
            managerUid_ = managerUid;
        }

        @Override
        public void OnManagerEvent(int eventType, long value)
        {
            int callerUid = Binder.getCallingUid();
            synchronized (lock_)
            {
                if (instance_ != connection_ || connection_.service_ == null ||
                    connection_.generation_ != generation_ || managerUid_ < 0 || callerUid != managerUid_)
                    return;
                // A callback belongs to the connection that received it, even after reconnect.
                NativeOnManagerEvent(generation_, eventType, value);
            }
        }
    }

    private static native void NativeOnManagerConnected(int generation, String packageName, String[] certificateDigests);

    private static native void NativeOnManagerDisconnected(int generation_);

    private static native void NativeOnManagerEvent(int generation, int eventType, long value);
}

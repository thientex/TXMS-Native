package TXMS.Fixture.Game;

import android.app.Application;
import android.util.Log;

public final class FixtureApplication extends Application
{
    @Override
    public void onCreate()
    {
        super.onCreate();
        Log.i("TXMS.FixtureGame", "application created pid=" + android.os.Process.myPid());
    }
}

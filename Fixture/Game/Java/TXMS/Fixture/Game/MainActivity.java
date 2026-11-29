package TXMS.Fixture.Game;

import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;

public final class MainActivity extends Activity
{
    @Override
    protected void onCreate(Bundle state)
    {
        super.onCreate(state);
        TextView text = new TextView(this);
        text.setText("TXMS fixture game running");
        setContentView(text);
        Log.i("TXMS.FixtureGame", "activity created pid=" + android.os.Process.myPid());
    }
}

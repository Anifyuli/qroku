// Runs Qroku's main() with "--sync": without a window, in a process of its own, as Qt starts only once in each.
package io.github.anifyuli.qroku;

import android.content.Context;
import android.content.Intent;
import android.os.Binder;
import android.os.IBinder;
import org.qtproject.qt.android.bindings.QtService;

public class SyncService extends QtService {
    @Override
    public IBinder onBind(Intent intent) { return new Binder(); } // Qt's own waits for a QAndroidService

    // alarms: as for Alarms.set(), which has to run in the app's own process. Null: as they are.
    public static void done(Context c, String alarms) {
        c.sendBroadcast(new Intent(c, Alarms.class).putExtra("list", alarms).putExtra("synced", true).addFlags(Intent.FLAG_RECEIVER_FOREGROUND));
        android.os.Process.killProcess(android.os.Process.myPid());
    }
}

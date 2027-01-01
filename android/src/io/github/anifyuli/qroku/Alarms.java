// The alarms of to-dos. Android wakes this up for the next one, also with Qroku closed or after a restart.
package io.github.anifyuli.qroku;

import android.app.AlarmManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.Build;
import android.text.format.DateUtils;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

public class Alarms extends BroadcastReceiver {
    private static final int FLAGS = PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT;

    // list: [{id, title, due}], due in ms since the epoch
    public static void set(Context c, String list, String channel) {
        prefs(c).edit().putString("list", list).putString("channel", channel).apply();
        ring(c);
    }

    @Override
    public void onReceive(Context c, Intent intent) {
        final String list = intent.getStringExtra("list"); // from SyncService
        if (list != null) prefs(c).edit().putString("list", list).apply();
        ring(c);
        if (intent.hasExtra("synced")) SyncJob.done();
    }

    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("alarms", Context.MODE_PRIVATE); }

    // Shows what has become due since the last time, and asks to be woken for the next one. As Shell::ring() does elsewhere.
    private static synchronized void ring(Context c) {
        final SharedPreferences p = prefs(c);
        final long now = System.currentTimeMillis(), until = p.getLong("until", now);
        long next = Long.MAX_VALUE;
        try {
            final JSONArray list = new JSONArray(p.getString("list", "[]"));
            for (int i = 0; i < list.length(); ++i) {
                final JSONObject a = list.getJSONObject(i);
                final long due = a.getLong("due");
                if (due > now) next = Math.min(next, due);
                else if (due > until) show(c, a.getString("id"), a.getString("title"), due, p.getString("channel", "Alarms"));
            }
        } catch (JSONException e) {
            return; // not written by set()
        }
        p.edit().putLong("until", now).apply();

        final AlarmManager m = c.getSystemService(AlarmManager.class);
        final PendingIntent wake = PendingIntent.getBroadcast(c, 0, new Intent(c, Alarms.class), FLAGS);
        m.cancel(wake);
        if (next == Long.MAX_VALUE) return;
        if (Build.VERSION.SDK_INT < 31 || m.canScheduleExactAlarms()) m.setExactAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, next, wake);
        else m.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, next, wake);
    }

    private static void show(Context c, String id, String title, long due, String channel) {
        final NotificationManager m = c.getSystemService(NotificationManager.class);
        m.createNotificationChannel(new NotificationChannel("alarms", channel, NotificationManager.IMPORTANCE_HIGH));
        // Qt hands the address to Shell::openLink().
        final Intent open = new Intent(Intent.ACTION_VIEW, Uri.parse("qroku:" + id), c, Activity.class)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        m.notify(id, 1, new Notification.Builder(c, "alarms")
            .setSmallIcon(R.drawable.alarm)
            .setContentTitle(title.isEmpty() ? c.getApplicationInfo().loadLabel(c.getPackageManager()) : title)
            .setContentText(DateUtils.formatDateTime(c, due, DateUtils.FORMAT_SHOW_DATE | DateUtils.FORMAT_SHOW_TIME))
            .setCategory(Notification.CATEGORY_REMINDER)
            .setContentIntent(PendingIntent.getActivity(c, 0, open, FLAGS))
            .setAutoCancel(true)
            .build());
    }
}

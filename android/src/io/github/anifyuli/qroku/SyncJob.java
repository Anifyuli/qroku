// Synchronises now and then with Qroku closed. Android decides when exactly: 15 minutes apart at the least.
package io.github.anifyuli.qroku;

import android.app.ActivityManager;
import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.os.Process;

public class SyncJob extends JobService {
    private static SyncJob running; // used on the main thread only
    private ServiceConnection work;
    private JobParameters job;

    // minutes: 0 for never
    public static void schedule(Context c, int minutes, boolean wifi) {
        final JobScheduler s = c.getSystemService(JobScheduler.class);
        final JobInfo had = s.getPendingJob(1);
        final long interval = minutes * 60000L;
        final int network = wifi ? JobInfo.NETWORK_TYPE_UNMETERED : JobInfo.NETWORK_TYPE_ANY;
        if (minutes == 0) { s.cancel(1); return; }
        if (had != null && had.getIntervalMillis() == interval && had.getNetworkType() == network) return; // anew, it would wait from now on
        s.schedule(new JobInfo.Builder(1, new ComponentName(c, SyncJob.class))
            .setPeriodic(interval).setRequiredNetworkType(network).setPersisted(true).build());
    }

    @Override
    public boolean onStartJob(JobParameters job) {
        this.job = job;
        running = this;
        work = new ServiceConnection() {
            @Override public void onServiceConnected(ComponentName name, IBinder binder) {}
            @Override public void onServiceDisconnected(ComponentName name) { done(); } // it crashed
        };
        if (bindService(new Intent(this, SyncService.class), work, Context.BIND_AUTO_CREATE)) return true;
        stop();
        return false;
    }

    @Override
    public boolean onStopJob(JobParameters job) { // no network any more, or it took too long
        stop();
        return false;
    }

    // SyncService says so by way of Alarms: Android need not tell of a service that ended soon.
    static void done() {
        final SyncJob was = running;
        if (was == null) return;
        was.stop();
        was.jobFinished(was.job, false);
    }

    private void stop() {
        running = null;
        if (work != null) unbindService(work);
        work = null;
        // Qt holds its main thread, so it would not hear of this.
        for (ActivityManager.RunningAppProcessInfo p : getSystemService(ActivityManager.class).getRunningAppProcesses())
            if (p.processName.endsWith(":sync")) Process.killProcess(p.pid);
    }
}

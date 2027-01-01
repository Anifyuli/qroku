package io.github.anifyuli.qroku;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Parcelable;
import java.util.ArrayList;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.qtproject.qt.android.bindings.QtActivity;

public class Activity extends QtActivity {
    private static String shared; // not fetched yet, as JSON

    // Android may start Qroku again for an old task and only then hand it the notification's address. Qt asks
    // getIntent() once it runs, which would still be the old one.
    @Override
    protected void onNewIntent(Intent intent) {
        setIntent(intent);
        share(intent);
        super.onNewIntent(intent);
    }

    @Override
    public void onCreate(Bundle state) {
        // Opened anew from the list of recent apps, it gets the same intent once more.
        if (state == null && (getIntent().getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) == 0) share(getIntent());
        super.onCreate(state);
    }

    private void share(Intent intent) {
        final boolean many = Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction());
        if (!many && !Intent.ACTION_SEND.equals(intent.getAction())) return;
        try {
            final ArrayList<Parcelable> streams = new ArrayList<>();
            if (many) {
                final ArrayList<Parcelable> l = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
                if (l != null) streams.addAll(l);
            } else if (intent.getParcelableExtra(Intent.EXTRA_STREAM) != null) streams.add(intent.getParcelableExtra(Intent.EXTRA_STREAM));
            final JSONArray files = new JSONArray();
            for (Parcelable p : streams) {
                // Only what the other app may read itself: not a path, and nothing of Qroku's own.
                if (!(p instanceof Uri) || !"content".equals(((Uri) p).getScheme())) continue;
                final String from = ((Uri) p).getAuthority();
                if (from != null && !from.substring(from.indexOf('@') + 1).startsWith(getPackageName())) files.put(p.toString());
            }
            final CharSequence title = intent.getCharSequenceExtra(Intent.EXTRA_SUBJECT), text = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
            final JSONObject o = new JSONObject();
            if (title != null) o.put("title", title.toString());
            if (text != null) o.put("text", text.toString());
            if (files.length() > 0) o.put("files", files);
            synchronized (Activity.class) { shared = o.toString(); }
        } catch (JSONException | RuntimeException e) { // another app's intent can hold anything
            android.util.Log.w("qroku", "cannot read what was shared", e);
        }
    }

    public static synchronized String takeShared() {
        final String s = shared;
        shared = null;
        return s == null ? "" : s;
    }
}

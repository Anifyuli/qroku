package io.github.anifyuli.qroku;

import android.content.Intent;
import org.qtproject.qt.android.bindings.QtActivity;

// Android may start Qroku again for an old task and only then hand it the notification's address. Qt asks
// getIntent() once it runs, which would still be the old one.
public class Activity extends QtActivity {
    @Override
    protected void onNewIntent(Intent intent) {
        setIntent(intent);
        super.onNewIntent(intent);
    }
}

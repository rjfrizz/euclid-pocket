package com.rjfrizz.euclidpocket;

import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;

import org.libsdl.app.SDLActivity;

// SDL's activity, plus one thing: asking for access to the shared storage,
// so the sets and SoundFonts can live in "EUCLID Pocket/" where any file
// manager or a USB cable can reach them. Without it the app uses its own
// folder (Android/data/com.rjfrizz.euclidpocket/files).
public class PocketActivity extends SDLActivity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (Exception e) {
                // No settings page for it: the app's own folder will do.
            }
        }
    }
}

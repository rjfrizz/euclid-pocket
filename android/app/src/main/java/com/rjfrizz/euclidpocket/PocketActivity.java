package com.rjfrizz.euclidpocket;

import android.Manifest;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.media.midi.MidiDevice;
import android.media.midi.MidiDeviceInfo;
import android.media.midi.MidiManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import android.provider.Settings;

import org.libsdl.app.SDLActivity;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

// SDL's activity, plus:
//  - asking for access to the shared storage, so the sets, SoundFonts and
//    samples can live in "EUCLID Pocket/" where any file manager or a USB
//    cable can reach them. Without it the app uses its own folder
//    (Android/data/com.rjfrizz.euclidpocket/files).
//  - MIDI out: listing the MIDI devices (USB, and Bluetooth ones found by a
//    scan), and opening one for the native code to send to (midi.cpp).
public class PocketActivity extends SDLActivity {
    private static PocketActivity self;
    private static final Handler main = new Handler(Looper.getMainLooper());
    // The Bluetooth MIDI service, which Bluetooth MIDI devices advertise.
    private static final ParcelUuid MIDI_SERVICE = ParcelUuid.fromString("03B80E5A-EDE8-4B33-A751-6CE34EC4C700");
    private static final int BLUETOOTH_REQUEST = 7;

    // Bluetooth MIDI devices seen by the last scan, by name.
    private static final Map<String, BluetoothDevice> found = Collections.synchronizedMap(new LinkedHashMap<>());
    private static MidiDevice open;
    private static volatile boolean scanning;

    static native void nativeMidiOpened(MidiDevice device, String name);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        self = this;
        if (Build.VERSION.SDK_INT >= 30 && !Environment.isExternalStorageManager()) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName())));
            } catch (Exception e) {
                // No settings page for it: the app's own folder will do.
            }
        }
    }

    // Quitting (Select + Start; SDL finishes the activity when the native
    // code returns): out of the recent apps too.
    @Override
    public void finish() {
        finishAndRemoveTask();
    }

    @Override
    protected void onDestroy() {
        closeOpen();
        final boolean quitting = isFinishing();
        super.onDestroy();
        // And the process ends, so opening it again starts afresh (the
        // native code's state, the SoundFonts and samples read again).
        if (quitting)
            main.postDelayed(() -> System.exit(0), 200);
    }

    private static MidiManager midi() {
        return self == null ? null : (MidiManager) self.getSystemService(Context.MIDI_SERVICE);
    }

    private static String nameOf(MidiDeviceInfo info) {
        Bundle p = info.getProperties();
        String n = p.getString(MidiDeviceInfo.PROPERTY_NAME);
        if (n == null || n.isEmpty())
            n = p.getString(MidiDeviceInfo.PROPERTY_PRODUCT);
        return n == null || n.isEmpty() ? "MIDI device " + info.getId() : n;
    }

    // Devices with an input port (something to play to).
    @SuppressWarnings("deprecation")
    private static List<MidiDeviceInfo> outputs() {
        List<MidiDeviceInfo> out = new ArrayList<>();
        MidiManager m = midi();
        if (m == null)
            return out;
        for (MidiDeviceInfo info : m.getDevices())
            if (info.getInputPortCount() > 0)
                out.add(info);
        return out;
    }

    // Called from native code: the MIDI devices, then the Bluetooth ones a
    // scan found that aren't open yet.
    public static String[] midiDeviceNames() {
        List<String> names = new ArrayList<>();
        for (MidiDeviceInfo info : outputs())
            names.add(nameOf(info));
        synchronized (found) {
            for (String n : found.keySet())
                if (!names.contains(n))
                    names.add(n);
        }
        return names.toArray(new String[0]);
    }

    private static void closeOpen() {
        if (open != null) {
            try {
                open.close();
            } catch (Exception e) {
                // Already gone.
            }
            open = null;
        }
    }

    // Called from native code: opens a device by name, in the background;
    // nativeMidiOpened hears how it went.
    public static void midiOpen(final String name) {
        main.post(() -> {
            MidiManager m = midi();
            closeOpen();
            if (m == null)
                return;
            MidiManager.OnDeviceOpenedListener done = device -> {
                open = device;
                nativeMidiOpened(device, device == null ? "" : name);
            };
            for (MidiDeviceInfo info : outputs())
                if (nameOf(info).equals(name)) {
                    m.openDevice(info, done, main);
                    return;
                }
            BluetoothDevice bt = found.get(name);
            if (bt != null && hasBluetoothAccess())
                m.openBluetoothDevice(bt, done, main);
            else
                nativeMidiOpened(null, "");
        });
    }

    private static boolean hasBluetoothAccess() {
        if (self == null)
            return false;
        if (Build.VERSION.SDK_INT >= 31)
            return self.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED
                    && self.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED;
        return self.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED;
    }

    // Called from native code: looks for Bluetooth MIDI devices for 10
    // seconds. Returns what to show.
    public static String midiScan() {
        if (self == null)
            return "No MIDI service";
        if (!hasBluetoothAccess()) {
            String[] wanted = Build.VERSION.SDK_INT >= 31
                    ? new String[] {Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT}
                    : new String[] {Manifest.permission.ACCESS_FINE_LOCATION};
            main.post(() -> self.requestPermissions(wanted, BLUETOOTH_REQUEST));
            return "Allow Bluetooth, then scan again";
        }
        BluetoothManager bm = (BluetoothManager) self.getSystemService(Context.BLUETOOTH_SERVICE);
        if (bm == null || bm.getAdapter() == null || !bm.getAdapter().isEnabled())
            return "Turn Bluetooth on, then scan again";
        if (scanning)
            return "Still scanning";
        final BluetoothLeScanner scanner = bm.getAdapter().getBluetoothLeScanner();
        if (scanner == null)
            return "Turn Bluetooth on, then scan again";
        final ScanCallback callback = new ScanCallback() {
            @Override
            public void onScanResult(int type, ScanResult result) {
                BluetoothDevice d = result.getDevice();
                String n = null;
                try {
                    n = d.getName();
                } catch (SecurityException e) {
                    // Permission taken back mid-scan.
                }
                if (n == null || n.isEmpty())
                    n = d.getAddress();
                found.put(n, d);
            }
        };
        List<ScanFilter> filters = new ArrayList<>();
        filters.add(new ScanFilter.Builder().setServiceUuid(MIDI_SERVICE).build());
        ScanSettings settings = new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build();
        main.post(() -> {
            try {
                scanning = true;
                scanner.startScan(filters, settings, callback);
                main.postDelayed(() -> {
                    try {
                        scanner.stopScan(callback);
                    } catch (Exception e) {
                        // Bluetooth went off.
                    }
                    scanning = false;
                }, 10000);
            } catch (SecurityException e) {
                scanning = false;
            }
        });
        return "Scanning for Bluetooth MIDI (10 s)...";
    }
}

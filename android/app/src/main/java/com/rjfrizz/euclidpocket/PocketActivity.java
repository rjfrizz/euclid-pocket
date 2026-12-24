package com.rjfrizz.euclidpocket;

import android.Manifest;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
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
    // The open device went away (unplugged, the Bluetooth link dropped or
    // never came up): why, to show.
    static native void nativeMidiLost(String why);
    private static String openName = "";
    private static boolean watching;
    // How long a Bluetooth device may take to connect before giving up.
    private static final int CONNECT_MS = 20000;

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

    private static String kindOf(MidiDeviceInfo info) {
        switch (info.getType()) {
            case MidiDeviceInfo.TYPE_USB: return "U";
            case MidiDeviceInfo.TYPE_BLUETOOTH: return "B";
            default: return "V";
        }
    }

    // Called from native code: the MIDI devices, then the Bluetooth ones a
    // scan found that aren't open yet, each "kind<tab>name" (U: USB, B:
    // Bluetooth, V: other). Bluetooth devices Android still lists aren't
    // offered unless they're the open one: they come from a scan (a dead
    // link can stay listed for a while).
    public static String[] midiDeviceNames() {
        List<String> names = new ArrayList<>();
        List<String> out = new ArrayList<>();
        int openId = open == null ? -1 : open.getInfo().getId();
        for (MidiDeviceInfo info : outputs()) {
            if (info.getType() == MidiDeviceInfo.TYPE_BLUETOOTH && info.getId() != openId)
                continue;
            String n = nameOf(info);
            if (names.contains(n))
                continue;
            names.add(n);
            out.add(kindOf(info) + "\t" + n);
        }
        synchronized (found) {
            for (String n : found.keySet())
                if (!names.contains(n)) {
                    names.add(n);
                    out.add("B\t" + n);
                }
        }
        return out.toArray(new String[0]);
    }

    // Is the open device's Bluetooth link up? 0: nothing open, 1:
    // connecting, 2: connected (or not Bluetooth).
    @SuppressWarnings("deprecation")
    public static int midiLinkState() {
        MidiDevice d = open;
        if (d == null)
            return 0;
        MidiDeviceInfo info = d.getInfo();
        if (info.getType() != MidiDeviceInfo.TYPE_BLUETOOTH || self == null)
            return 2;
        BluetoothDevice bt = info.getProperties().getParcelable(MidiDeviceInfo.PROPERTY_BLUETOOTH_DEVICE);
        BluetoothManager bm = (BluetoothManager) self.getSystemService(Context.BLUETOOTH_SERVICE);
        if (bt == null || bm == null)
            return 2;
        try {
            return bm.getConnectionState(bt, BluetoothProfile.GATT) == BluetoothProfile.STATE_CONNECTED ? 2 : 1;
        } catch (SecurityException e) {
            return 2;
        }
    }

    // Hears devices going away, so a dead one isn't shown as connected.
    private static void watch(MidiManager m) {
        if (watching)
            return;
        watching = true;
        m.registerDeviceCallback(new MidiManager.DeviceCallback() {
            @Override
            public void onDeviceRemoved(MidiDeviceInfo info) {
                if (open != null && open.getInfo().getId() == info.getId())
                    lost(info.getType() == MidiDeviceInfo.TYPE_BLUETOOTH
                            ? openName + ": Bluetooth disconnected"
                            : openName + " unplugged");
            }
        }, main);
    }

    private static void lost(String why) {
        closeOpen();
        openName = "";
        nativeMidiLost(why);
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
            openName = "";
            if (m == null)
                return;
            watch(m);
            MidiManager.OnDeviceOpenedListener done = device -> {
                open = device;
                openName = device == null ? "" : name;
                nativeMidiOpened(device, device == null ? "" : name);
                // Bluetooth: the device comes before its link; give up if
                // the link isn't up in time (pairing refused, out of range).
                if (device != null && device.getInfo().getType() == MidiDeviceInfo.TYPE_BLUETOOTH)
                    main.postDelayed(() -> {
                        if (open == device && midiLinkState() == 1)
                            lost(name + ": Bluetooth didn't connect (pair it, then pick it again)");
                    }, CONNECT_MS);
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

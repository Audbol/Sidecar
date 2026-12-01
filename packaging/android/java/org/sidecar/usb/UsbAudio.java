package org.sidecar.usb;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Build;

import java.util.HashMap;

/** Sidecar's own USB audio driver, Android's side (docs/ANDROID-USB-AUDIO.md): finds USB devices
    with an audio interface, asks the user's permission and opens them. Native code
    (src/engine/usbaudio) does the rest on the file descriptor, through Linux's usbfs. */
public final class UsbAudio
{
    private static final String PERMISSION_ACTION = "org.sidecar.usb.PERMISSION";
    private static final HashMap<String, UsbDeviceConnection> connections = new HashMap<>();

    private UsbAudio() {}

    /** One line a device with an audio interface: name, vendor, product, permitted (1 or 0),
        maker, product name; tab-separated. */
    public static String listDevices (Context context)
    {
        final UsbManager manager = manager (context);
        if (manager == null)
            return "";
        final StringBuilder out = new StringBuilder();
        for (UsbDevice d : manager.getDeviceList().values())
        {
            if (! hasAudioInterface (d))
                continue;
            out.append (d.getDeviceName()).append ('\t')
               .append (d.getVendorId()).append ('\t')
               .append (d.getProductId()).append ('\t')
               .append (manager.hasPermission (d) ? '1' : '0').append ('\t')
               .append (clean (maker (d))).append ('\t')
               .append (clean (product (d))).append ('\n');
        }
        return out.toString();
    }

    /** Shows Android's question; listDevices says when it's been answered yes. */
    public static void requestPermission (Context context, String name)
    {
        final UsbManager manager = manager (context);
        final UsbDevice device = find (manager, name);
        if (device == null || manager.hasPermission (device))
            return;
        // Android adds the answer to the intent, so it must be mutable (Android 12+), and
        // explicit (our own package) for that to be allowed (Android 14+).
        final Intent intent = new Intent (PERMISSION_ACTION).setPackage (context.getPackageName());
        final int flags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
        manager.requestPermission (device, PendingIntent.getBroadcast (context, 0, intent, flags));
    }

    /** The device's file descriptor, opening it if needed; -1 without permission or when it fails. */
    public static synchronized int open (Context context, String name)
    {
        final UsbDeviceConnection open = connections.get (name);
        if (open != null)
            return open.getFileDescriptor();
        final UsbManager manager = manager (context);
        final UsbDevice device = find (manager, name);
        if (device == null || ! manager.hasPermission (device))
            return -1;
        final UsbDeviceConnection connection = manager.openDevice (device);
        if (connection == null)
            return -1;
        connections.put (name, connection);
        return connection.getFileDescriptor();
    }

    public static synchronized byte[] rawDescriptors (String name)
    {
        final UsbDeviceConnection connection = connections.get (name);
        return connection != null ? connection.getRawDescriptors() : null;
    }

    /** The built-in speaker's audio device id, 0 when there's none. The USB driver's real-time
        callback plays its silence there, not on a USB interface Android still thinks it has. */
    public static int builtInSpeaker (Context context)
    {
        final AudioManager audio = (AudioManager) context.getSystemService (Context.AUDIO_SERVICE);
        if (audio == null)
            return 0;
        for (AudioDeviceInfo d : audio.getDevices (AudioManager.GET_DEVICES_OUTPUTS))
            if (d.getType() == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER)
                return d.getId();
        return 0;
    }

    public static synchronized void close (String name)
    {
        final UsbDeviceConnection connection = connections.remove (name);
        if (connection != null)
            connection.close();
    }

    private static UsbManager manager (Context context)
    {
        return (UsbManager) context.getSystemService (Context.USB_SERVICE);
    }

    private static UsbDevice find (UsbManager manager, String name)
    {
        return manager != null ? manager.getDeviceList().get (name) : null;
    }

    private static boolean hasAudioInterface (UsbDevice d)
    {
        if (d.getDeviceClass() == UsbConstants.USB_CLASS_AUDIO)
            return true;
        for (int i = 0; i < d.getInterfaceCount(); ++i)
            if (d.getInterface (i).getInterfaceClass() == UsbConstants.USB_CLASS_AUDIO)
                return true;
        return false;
    }

    private static String maker (UsbDevice d)
    {
        try { return d.getManufacturerName(); } catch (SecurityException e) { return null; }
    }

    private static String product (UsbDevice d)
    {
        try { return d.getProductName(); } catch (SecurityException e) { return null; }
    }

    private static String clean (String s)
    {
        return s == null ? "" : s.replace ('\t', ' ').replace ('\n', ' ');
    }
}

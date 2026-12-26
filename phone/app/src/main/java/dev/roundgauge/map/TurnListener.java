package dev.roundgauge.map;

import android.app.Notification;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.Icon;
import android.os.Bundle;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

/** Reads the next turn from the notification of Google Maps. Looks at no other app. */
public class TurnListener extends NotificationListenerService {
    static final String MAPS = "com.google.android.apps.maps";
    static final int ICON = 64;
    private String shown;
    static volatile Turn turn; // kept for a service that starts later
    static volatile byte[] arrow;
    static volatile boolean connected;

    @Override public void onListenerDisconnected() { connected = false; }
    @Override public void onDestroy() { connected = false; super.onDestroy(); }

    @Override public void onListenerConnected() {
        connected = true;
        for (StatusBarNotification n : getActiveNotifications()) onNotificationPosted(n);
    }

    @Override public void onNotificationPosted(StatusBarNotification n) {
        if (!MAPS.equals(n.getPackageName()) || !n.isOngoing() || !navigates(n.getNotification())) return;
        Bundle x = n.getNotification().extras;
        Turn t = Turn.parse(text(x, Notification.EXTRA_TITLE), text(x, Notification.EXTRA_TEXT), text(x, Notification.EXTRA_SUB_TEXT));
        if (t == null) return;
        shown = n.getKey();
        Icon icon = n.getNotification().getLargeIcon();
        byte[] a = icon == null ? null : alpha(icon.loadDrawable(this));
        arrow = a == null ? new byte[ICON * ICON / 2] : a; // an old arrow would mislead
        turn = t;
        GaugeService s = GaugeService.running;
        if (s != null) s.turn(t, arrow);
    }

    private static boolean navigates(Notification n) {
        return Notification.CATEGORY_NAVIGATION.equals(n.category) || (n.getGroup() != null && n.getGroup().contains("navigation"));
    }

    @Override public void onNotificationRemoved(StatusBarNotification n) {
        if (!n.getKey().equals(shown)) return;
        shown = null;
        turn = null;
        GaugeService s = GaugeService.running;
        if (s != null) s.turn(null, null);
    }

    private static String text(Bundle x, String key) {
        CharSequence c = x.getCharSequence(key);
        return c == null ? "" : c.toString();
    }

    /** The arrow as 4 bit alpha values, two to a byte. It may lie on a colored plate. */
    static byte[] alpha(Drawable d) {
        if (d == null) return null;
        Bitmap b = Bitmap.createBitmap(ICON, ICON, Bitmap.Config.ARGB_8888);
        d.setBounds(0, 0, ICON, ICON);
        d.draw(new Canvas(b));
        int[] p = new int[ICON * ICON];
        b.getPixels(p, 0, ICON, 0, 0, ICON, ICON);
        int solid = 0;
        for (int c : p) if (c >>> 24 > 200) solid++;
        boolean plate = solid > p.length * 7 / 10;
        int ground = light(p[ICON * (ICON / 2) + 3]);
        byte[] out = new byte[p.length / 2];
        for (int i = 0; i < p.length; i++) {
            int a = plate ? Math.min(255, 2 * Math.abs(light(p[i]) - ground)) * (p[i] >>> 24) / 255 : p[i] >>> 24;
            out[i / 2] |= (byte) (a >> 4 << (i % 2 * 4));
        }
        return out;
    }

    private static int light(int c) { return ((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10; }
}

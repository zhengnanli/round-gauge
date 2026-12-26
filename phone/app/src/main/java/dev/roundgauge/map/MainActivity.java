package dev.roundgauge.map;

import android.Manifest;
import android.app.Activity;
import android.app.NotificationManager;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.widget.*;

public class MainActivity extends Activity {
    private static final String[] NEEDS = {Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION,
            Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.POST_NOTIFICATIONS};
    private static final String ROUTE = "san_francisco"; // in the assets
    private static final int INK = 0xFFF3ECFF, SOFT = 0xFFB9A8D8;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private TextView link, map, turns;
    private Button start, demo, access;
    private String wantDemo;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(dp(24), dp(24), dp(24), dp(24));
        text(page, "Round Gauge", 30, INK);
        link = text(page, "", 18, INK);
        map = text(page, "", 15, SOFT);
        start = button(page, "Start", v -> { if (GaugeService.running != null && GaugeService.demo == null) stop(); else start(null); });
        demo = button(page, "", v -> { if (GaugeService.demo != null) stop(); else start(ROUTE); });
        turns = text(page, "", 15, SOFT);
        access = button(page, "Allow reading Google Maps turns", v -> startActivity(
                new Intent(Settings.ACTION_NOTIFICATION_LISTENER_DETAIL_SETTINGS).putExtra(
                        Settings.EXTRA_NOTIFICATION_LISTENER_COMPONENT_NAME, new ComponentName(this, TurnListener.class).flattenToString())));
        text(page, "OpenFreeMap \u00a9 OpenMapTiles, data from OpenStreetMap.\n\n"
                + "The map comes from the SD card of the gauge. Where the card has none, the app asks OpenFreeMap for the map squares around you, each about 2 km wide. "
                + "Your position goes to the gauge only. Of all notifications, the app uses only those of Google Maps.", 13, SOFT)
                .setOnClickListener(v -> startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://www.openstreetmap.org/copyright"))));
        ScrollView scroll = new ScrollView(this);
        scroll.setFitsSystemWindows(true);
        scroll.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[]{0xFF1A0B3B, 0xFF3A1560, 0xFF12062A}));
        scroll.addView(page);
        setContentView(scroll);
        if (b == null) onNewIntent(getIntent());
    }

    /** For tests: adb shell am start -n dev.roundgauge.map/.MainActivity --es demo san_francisco (or "off": the real position) */
    @Override protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        String route = i.getStringExtra(GaugeService.DEMO);
        if (ROUTE.equals(route)) start(route);
        else if ("off".equals(route)) start(null);
    }

    @Override protected void onResume() { super.onResume(); handler.post(refresh); }
    @Override protected void onPause() { super.onPause(); handler.removeCallbacks(refresh); }

    private final Runnable refresh = new Runnable() {
        @Override public void run() {
            boolean on = GaugeService.running != null, allowed = getSystemService(NotificationManager.class)
                    .isNotificationListenerAccessGranted(new ComponentName(MainActivity.this, TurnListener.class));
            link.setText(GaugeService.linkState);
            map.setText(GaugeService.mapState);
            start.setText(on && GaugeService.demo == null ? "Stop" : "Start");
            demo.setText(GaugeService.demo != null ? "Stop the demo drive" : "Demo drive in San Francisco");
            Turn turn = TurnListener.turn;
            turns.setText(!allowed ? "Turns: not allowed yet" : on && !TurnListener.connected ? "Turns: connecting to the notifications"
                    : turn == null ? "Turns: start navigation in Google Maps" : "Turns: " + turn.distance + "  " + turn.street);
            access.setVisibility(allowed ? View.GONE : View.VISIBLE);
            handler.postDelayed(this, 500);
        }
    };

    private void start(String d) {
        wantDemo = d;
        for (String p : NEEDS)
            if (checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED && !p.equals(Manifest.permission.POST_NOTIFICATIONS)) {
                requestPermissions(NEEDS, 1);
                return;
            }
        startForegroundService(new Intent(this, GaugeService.class).putExtra(GaugeService.DEMO, d));
    }

    private void stop() { stopService(new Intent(this, GaugeService.class)); }

    @Override public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        for (int i = 0; i < names.length; i++)
            if (results[i] != PackageManager.PERMISSION_GRANTED && !names[i].equals(Manifest.permission.POST_NOTIFICATIONS)) {
                Toast.makeText(this, "The map needs precise location and Bluetooth", Toast.LENGTH_LONG).show();
                return;
            }
        if (names.length > 0) start(wantDemo);
    }

    private TextView text(LinearLayout page, String s, int size, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(color);
        t.setPadding(0, dp(8), 0, dp(8));
        page.addView(t);
        return t;
    }

    private Button button(LinearLayout page, String s, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(s);
        b.setAllCaps(false);
        b.setTextSize(17);
        b.setTextColor(Color.WHITE);
        b.setGravity(Gravity.CENTER);
        GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT, new int[]{0xFFD93A92, 0xFFFF7A50});
        g.setCornerRadius(dp(26));
        b.setBackground(g);
        b.setOnClickListener(l);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, dp(52));
        p.setMargins(0, dp(10), 0, dp(10));
        page.addView(b, p);
        return b;
    }

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }
}

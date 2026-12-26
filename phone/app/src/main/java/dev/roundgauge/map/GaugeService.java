package dev.roundgauge.map;

import android.annotation.SuppressLint;
import android.app.*;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.graphics.*;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.*;
import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.*;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Sends position, roads and turns to the gauge while it runs. */
public class GaugeService extends Service implements GaugeLink.Listener {
    static final String DEMO = "demo", STOP = "stop";
    static volatile GaugeService running;
    static volatile String linkState = "Stopped", mapState = "";
    static volatile String demo; // the route, null: the real position

    private static final int POSITION = 1, TILE = 2, TURN = 3, ARROW = 4, ROAD = 5, CLOCK = 7; // main/map.h
    private static final double UNITS = 4096, WORLD = 1 << 26;
    private static final double REACH_M = 900;  // farther than the gauge shows
    private static final int GAUGE_TILES = 6;   // TILES in main/map.c

    private HandlerThread thread;
    private Handler handler;
    private ExecutorService loader;
    private Tiles tiles;
    private GaugeLink link;
    private final Map<Long, TileEncoder> loaded = new HashMap<>();
    private final Set<Long> loading = new HashSet<>(), sent = new HashSet<>(), queued = new HashSet<>();
    private final Map<Long, Boolean> onCard = new HashMap<>(); // null: asked, no answer yet
    private long retryAt;
    private double x, y, metersPerUnit = 0.5;
    private float bearing, speed;
    private boolean havePosition;
    private String road = "";
    private Turn turn;
    private byte[] arrow, sentArrow;
    private long demoStart;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public void onCreate() {
        NotificationChannel c = new NotificationChannel("run", "Gauge link", NotificationManager.IMPORTANCE_LOW);
        getSystemService(NotificationManager.class).createNotificationChannel(c);
        startForeground(1, note("Starting"), ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION | ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
        thread = new HandlerThread("gauge");
        thread.start();
        handler = new Handler(thread.getLooper());
        loader = Executors.newSingleThreadExecutor();
        tiles = new Tiles(getCacheDir());
        link = new GaugeLink(this, handler, this);
        handler.post(link::open);
        handler.post(this::startLocation);
        handler.post(readTurns);
        running = this;
    }

    @Override public int onStartCommand(Intent i, int flags, int id) {
        if (i != null && STOP.equals(i.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }
        String d = i == null ? null : i.getStringExtra(DEMO);
        handler.post(() -> {
            demo = d;
            turn = d != null ? null : TurnListener.turn;
            arrow = d != null ? null : TurnListener.arrow;
            sendTurn();
            handler.removeCallbacks(demoStep);
            demoStart = SystemClock.elapsedRealtime();
            if (d == null) return;
            try { drive = new DemoDrive(getAssets().open(d + ".txt")); } catch (java.io.IOException e) { throw new java.io.UncheckedIOException(e); }
            handler.post(demoStep);
        });
        return START_NOT_STICKY;
    }

    @Override public void onDestroy() {
        running = null;
        demo = null;
        getSystemService(LocationManager.class).removeUpdates(gps);
        handler.removeCallbacksAndMessages(null);
        handler.post(() -> { link.close(); thread.quitSafely(); });
        loader.shutdownNow();
        linkState = "Stopped";
        mapState = "";
    }

    private Notification note(String text) {
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, GaugeService.class).setAction(STOP), PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, "run").setSmallIcon(R.drawable.arrow).setContentTitle("Round Gauge").setContentText(text)
                .setContentIntent(open).setOngoing(true).addAction(new Notification.Action.Builder(null, "Stop", stop).build()).build();
    }

    /** Android may forget to connect the reader of the notifications, for example after an update of the app. */
    private final Runnable readTurns = new Runnable() {
        private int tries;
        @Override public void run() {
            ComponentName reader = new ComponentName(GaugeService.this, TurnListener.class);
            if (TurnListener.connected) tries = 0;
            else if (getSystemService(NotificationManager.class).isNotificationListenerAccessGranted(reader)) {
                if (++tries % 3 != 0) android.service.notification.NotificationListenerService.requestRebind(reader);
                else for (int state : new int[]{PackageManager.COMPONENT_ENABLED_STATE_DISABLED, PackageManager.COMPONENT_ENABLED_STATE_ENABLED})
                    getPackageManager().setComponentEnabledSetting(reader, state, PackageManager.DONT_KILL_APP);
            }
            handler.postDelayed(this, TurnListener.connected ? 30000 : 4000);
        }
    };

    // Position

    private final LocationListener gps = new LocationListener() {
        @Override public void onLocationChanged(Location l) {
            if (demo != null) return;
            speed = l.hasSpeed() ? l.getSpeed() : 0;
            if (l.hasBearing() && speed > 1.2) bearing = l.getBearing(); // standing still it is noise
            moved(l.getLatitude(), l.getLongitude());
        }
        @Override public void onProviderDisabled(String p) { mapState = "Location is off"; }
    };

    @SuppressLint("MissingPermission")
    private void startLocation() {
        getSystemService(LocationManager.class).requestLocationUpdates(LocationManager.FUSED_PROVIDER,
                new android.location.LocationRequest.Builder(1000).setQuality(android.location.LocationRequest.QUALITY_HIGH_ACCURACY).build(),
                handler::post, gps);
    }

    private DemoDrive drive;
    private final Runnable demoStep = new Runnable() {
        @Override public void run() {
            drive.at((SystemClock.elapsedRealtime() - demoStart) / 1000.0);
            speed = (float) drive.speed;
            bearing = (float) drive.bearing;
            moved(drive.latitude, drive.longitude);
            turn = drive.turn;
            arrow = demoArrow(drive.way);
            sendTurn();
            handler.postDelayed(this, 1000);
        }
    };

    private void moved(double latitude, double longitude) {
        x = (longitude + 180) / 360 * WORLD;
        double s = Math.toRadians(latitude);
        y = (1 - Math.log(Math.tan(s) + 1 / Math.cos(s)) / Math.PI) / 2 * WORLD;
        metersPerUnit = Math.cos(s) * 40075016.7 / WORLD;
        havePosition = true;
        sendPosition();
        wantTiles();
        String now = roadHere();
        if (now != null && !now.equals(road)) { road = now; sendRoad(); }
    }

    // Roads

    private static long key(int tx, int ty) { return (long) tx << 32 | ty; }

    private double distance(long key) {
        return Math.hypot(((int) (key >> 32) + 0.5) * UNITS - x, ((int) key + 0.5) * UNITS - y);
    }

    private void wantTiles() {
        double reach = REACH_M / metersPerUnit;
        List<Long> want = new ArrayList<>();
        for (int tx = (int) ((x - reach) / UNITS); tx <= (int) ((x + reach) / UNITS); tx++)
            for (int ty = (int) ((y - reach) / UNITS); ty <= (int) ((y + reach) / UNITS); ty++) want.add(key(tx, ty));
        want.sort(Comparator.comparingDouble(this::distance));
        loaded.keySet().removeIf(k -> distance(k) > 3 * UNITS);
        for (long k : want) {
            if (!link.ready()) break;
            if (!onCard.containsKey(k)) { onCard.put(k, null); link.ask(k); }
            if (!Boolean.FALSE.equals(onCard.get(k))) continue; // the gauge has it, or has not answered
            TileEncoder t = loaded.get(k);
            if (t == null) load(k);
            else if (!sent.contains(k) && queued.isEmpty()) { // the nearest first, one at a time
                queued.add(k);
                link.sendLarge(TILE, k, t.bytes);
            }
        }
        int have = 0;
        int card = 0;
        for (long k : want) if (sent.contains(k)) have++; else if (Boolean.TRUE.equals(onCard.get(k))) card++;
        if (SystemClock.elapsedRealtime() > retryAt) mapState = !link.ready() ? "" : card == want.size() ? "Map: from the SD card of the gauge"
                : "Map: from the phone, " + (have + card) + " of " + want.size() + " squares on the gauge";
    }

    private void load(long k) {
        if (loading.contains(k) || SystemClock.elapsedRealtime() < retryAt) return;
        loading.add(k);
        loader.execute(() -> {
            TileEncoder t = null;
            String problem = null;
            try { t = tiles.load((int) (k >> 32), (int) k); } catch (Exception e) { problem = String.valueOf(e.getMessage()); }
            final TileEncoder done = t;
            final String why = problem;
            handler.post(() -> {
                loading.remove(k);
                if (done != null) { loaded.put(k, done); if (havePosition) wantTiles(); }
                else { mapState = "No map: " + why; retryAt = SystemClock.elapsedRealtime() + 15000; }
            });
        });
    }

    /** The nearest named road within 25 m. Null when the gauge finds it itself. */
    private String roadHere() {
        long here = key((int) (x / UNITS), (int) (y / UNITS));
        if (!Boolean.FALSE.equals(onCard.get(here))) return null;
        TileEncoder t = loaded.get(here);
        if (t == null) return "";
        double px = x % UNITS, py = y % UNITS, best = 25 / metersPerUnit;
        String name = "";
        for (TileEncoder.Road r : t.roads)
            for (int[] l : r.lines)
                for (int i = 0; i + 3 < l.length; i += 2) {
                    double d = TileEncoder.distance(px, py, l[i], l[i + 1], l[i + 2], l[i + 3]);
                    if (d < best) { best = d; name = r.name; }
                }
        return Turn.latin(name);
    }

    // To the gauge

    void turn(Turn t, byte[] icon) { // from TurnListener
        handler.post(() -> {
            if (demo != null) return;
            turn = t;
            if (icon != null) arrow = icon;
            sendTurn();
        });
    }

    private void sendPosition() {
        link.send(POSITION, ByteBuffer.allocate(demo == null ? 14 : 15).order(ByteOrder.LITTLE_ENDIAN).putInt((int) (x * 16)).putInt((int) (y * 16))
                .putShort((short) (bearing * 100)).putShort((short) (Math.min(speed, 600) * 100)).putShort((short) (metersPerUnit * 10000)).put(demo == null ? new byte[0] : new byte[]{1}).array());
    }

    private void sendRoad() { link.send(ROAD, road.getBytes(StandardCharsets.US_ASCII)); }

    private void sendTurn() {
        if (turn == null) { link.send(TURN, new byte[0]); return; }
        if (link.ready() && arrow != null && !Arrays.equals(arrow, sentArrow)) { sentArrow = arrow; link.send(ARROW, arrow); }
        ByteArrayOutputStream b = new ByteArrayOutputStream();
        b.write(turn.meters);
        b.write(turn.meters >> 8);
        for (String s : new String[]{turn.distance, turn.street, turn.arrival}) {
            byte[] c = s.getBytes(StandardCharsets.US_ASCII);
            b.write(c, 0, Math.min(c.length, 60));
            b.write(0);
        }
        link.send(TURN, b.toByteArray());
    }

    @Override public void linkChanged(String state, boolean ready) {
        linkState = state;
        getSystemService(NotificationManager.class).notify(1, note(state));
        handler.removeCallbacks(setClock);
        tilesLost();
        onCard.clear();
        road = "";
        if (!ready) return;
        handler.post(setClock);
        if (havePosition) { sendPosition(); wantTiles(); }
        sendTurn();
    }

    @Override public void tileSent(long key) {
        queued.remove(key);
        // The gauge keeps the nearest ones; follow what it does.
        if (sent.size() == GAUGE_TILES) sent.remove(Collections.max(sent, Comparator.comparingDouble(this::distance)));
        sent.add(key);
        wantTiles();
    }

    /** The gauge shows the time of the phone, also after a change of the time zone. */
    private final Runnable setClock = new Runnable() {
        @Override public void run() {
            java.time.LocalTime t = java.time.LocalTime.now();
            link.send(CLOCK, new byte[]{(byte) t.getHour(), (byte) t.getMinute(), (byte) t.getSecond()});
            handler.postDelayed(this, 10 * 60 * 1000);
        }
    };

    @Override public void tileOnCard(long key, boolean there) {
        onCard.put(key, there);
        wantTiles();
    }

    @Override public void tilesLost() {
        sent.clear();
        queued.clear();
        sentArrow = null;
    }

    private static byte[] demoArrow(char turn) {
        Bitmap b = Bitmap.createBitmap(TurnListener.ICON, TurnListener.ICON, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        if (turn == 'L') c.scale(-1, 1, 32, 32);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setColor(Color.WHITE);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(9);
        Path way = new Path();
        if (turn == 'S') { way.moveTo(32, 58); way.lineTo(32, 22); }
        else { way.moveTo(14, 58); way.lineTo(14, 34); way.quadTo(14, 22, 26, 22); way.lineTo(46, 22); }
        c.drawPath(way, p);
        p.setStyle(Paint.Style.FILL);
        Path head = new Path();
        if (turn == 'S') { head.moveTo(16, 25); head.lineTo(32, 6); head.lineTo(48, 25); }
        else { head.moveTo(42, 6); head.lineTo(61, 22); head.lineTo(42, 38); }
        head.close();
        c.drawPath(head, p);
        return TurnListener.alpha(new android.graphics.drawable.BitmapDrawable(null, b));
    }
}

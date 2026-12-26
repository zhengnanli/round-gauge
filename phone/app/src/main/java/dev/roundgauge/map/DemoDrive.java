package dev.roundgauge.map;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

/** Follows a route from the assets, to see the map without driving. tools/demo_drive.py does the same. */
final class DemoDrive {
    private final List<double[]> at = new ArrayList<>(); // latitude, longitude, m/s
    private final Map<Integer, String[]> turns = new HashMap<>(); // way (L, R or S), street

    double latitude, longitude, bearing, speed;
    Turn turn;
    char way;

    DemoDrive(InputStream route) throws IOException {
        try (BufferedReader r = new BufferedReader(new InputStreamReader(route, StandardCharsets.UTF_8))) {
            for (String l; (l = r.readLine()) != null; ) {
                if (l.isEmpty() || l.charAt(0) == '#') continue;
                String[] c = l.split(" ", 5);
                if (c.length == 5 && !at.isEmpty()) turns.put(at.size(), new String[]{c[3], c[4]});
                at.add(new double[]{Double.parseDouble(c[0]), Double.parseDouble(c[1]), Double.parseDouble(c[2])});
            }
        }
    }

    private double[] flat(int i) {
        double[] a = at.get(i), b = at.get(i + 1);
        return new double[]{(b[1] - a[1]) * Math.cos(Math.toRadians(a[0])) * 111320, (b[0] - a[0]) * 111320};
    }

    private double length(int i) { return Math.hypot(flat(i)[0], flat(i)[1]); }

    /** Where the car is after some seconds; at the end it starts again. */
    void at(double seconds) {
        final int legs = at.size() - 1;
        double total = 0;
        for (int i = 0; i < legs; i++) total += length(i) / at.get(i)[2];
        seconds %= total;
        int leg = 0;
        for (double s; leg + 1 < legs && seconds > (s = length(leg) / at.get(leg)[2]); leg++) seconds -= s;
        double[] from = at.get(leg), to = at.get(leg + 1), way = flat(leg);
        speed = from[2];
        double done = Math.min(seconds * speed, length(leg)), t = done / length(leg), left = length(leg) - done, rest = left;
        latitude = from[0] + t * (to[0] - from[0]);
        longitude = from[1] + t * (to[1] - from[1]);
        bearing = (Math.toDegrees(Math.atan2(way[0], way[1])) + 360) % 360;
        int k = leg + 1;
        for (; k < legs && !turns.containsKey(k); k++) left += length(k);
        for (int i = leg + 1; i < legs; i++) rest += length(i);
        String[] next = turns.get(k);
        this.way = next == null ? 'S' : next[0].charAt(0);
        turn = next == null ? null : new Turn((int) left, Math.round(left / 10) * 10 + " m", next[1], String.format(Locale.US, "Demo  %.1f km", rest / 1000));
    }
}

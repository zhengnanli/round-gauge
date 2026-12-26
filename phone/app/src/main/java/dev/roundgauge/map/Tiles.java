package dev.roundgauge.map;

import java.io.*;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.file.Files;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.GZIPInputStream;

/** Map tiles from OpenFreeMap, one at a time, kept on the phone. */
final class Tiles {
    private static final int MAX_FILES = 600;
    private static final long KEEP_MS = 30L * 24 * 3600 * 1000;
    private final File folder;
    private String template;

    Tiles(File cache) {
        folder = new File(cache, "tiles");
        folder.mkdirs();
    }

    TileEncoder load(int x, int y) throws IOException {
        File f = new File(folder, x + "-" + y + ".pbf");
        byte[] data;
        if (f.exists() && System.currentTimeMillis() - f.lastModified() < KEEP_MS) data = Files.readAllBytes(f.toPath());
        else {
            try {
                if (template == null) {
                    Matcher m = Pattern.compile("\"tiles\"\\s*:\\s*\\[\\s*\"([^\"]+)\"").matcher(new String(get("https://tiles.openfreemap.org/planet")));
                    if (!m.find()) throw new IOException("No tile address");
                    template = m.group(1);
                }
                data = get(template.replace("{z}", "14").replace("{x}", "" + x).replace("{y}", "" + y));
            } catch (IOException e) {
                if (!f.exists()) throw e;
                data = Files.readAllBytes(f.toPath()); // old roads are better than none
            }
            File part = new File(folder, "part");
            Files.write(part.toPath(), data);
            if (!part.renameTo(f)) part.delete();
            trim();
        }
        try {
            return new TileEncoder(x, y, data);
        } catch (RuntimeException e) {
            f.delete();
            throw new IOException("Broken tile", e);
        }
    }

    private void trim() {
        File[] all = folder.listFiles();
        if (all == null || all.length <= MAX_FILES) return;
        java.util.Arrays.sort(all, java.util.Comparator.comparingLong(File::lastModified));
        for (int i = 0; i < all.length - MAX_FILES; i++) all[i].delete();
    }

    private static byte[] get(String address) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(address).openConnection();
        try {
            c.setConnectTimeout(10000);
            c.setReadTimeout(15000);
            c.setRequestProperty("User-Agent", "RoundGaugeMap/0.1");
            c.setRequestProperty("Accept-Encoding", "gzip");
            if (c.getResponseCode() == 204 || c.getResponseCode() == 404) return new byte[0]; // open sea
            if (c.getResponseCode() != 200) throw new IOException("Map server says " + c.getResponseCode());
            InputStream in = c.getInputStream();
            if ("gzip".equals(c.getContentEncoding())) in = new GZIPInputStream(in);
            return in.readAllBytes();
        } finally {
            c.disconnect();
        }
    }
}

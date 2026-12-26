package dev.roundgauge.map;

import java.text.Normalizer;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The next turn, as text for the gauge. Plain Java, so that it can be tested on the desktop. */
public final class Turn {
    // Google writes the units in the language of the phone.
    private static final Pattern DISTANCE = Pattern.compile(
            "(\\d+(?:[.,]\\d+)?)\\s*(km|mi|ft|yd|m|公里|千米|英里|英尺|码|米)(?![A-Za-z])", Pattern.CASE_INSENSITIVE);

    public final int meters;
    public final String distance, street, arrival;

    Turn(int meters, String distance, String street, String arrival) {
        this.meters = meters;
        this.distance = distance;
        this.street = street;
        this.arrival = arrival;
    }

    /** Returns null when there is nothing to show. */
    public static Turn parse(String title, String text, String subText) {
        String arrival = latin(english(subText));
        Matcher m = DISTANCE.matcher(title);
        boolean inTitle = m.find();
        if (!inTitle) {
            m = DISTANCE.matcher(text);
            if (!m.find()) { // before the first move there is only a direction, such as "Head west"
                String way = way(title + " " + text), name = latin(text);
                if (way.isEmpty()) way = latin(title);
                if (way.isEmpty() && name.isEmpty()) return null;
                return new Turn(65535, way.isEmpty() ? name : way, way.isEmpty() ? "" : name, arrival);
            }
        }
        double v = Double.parseDouble(m.group(1).replace(',', '.'));
        String unit;
        double scale;
        switch (m.group(2).toLowerCase()) {
            case "km": case "公里": case "千米": unit = "km"; scale = 1000; break;
            case "mi": case "英里": unit = "mi"; scale = 1609.344; break;
            case "ft": case "英尺": unit = "ft"; scale = 0.3048; break;
            case "yd": case "码": unit = "yd"; scale = 0.9144; break;
            default: unit = "m"; scale = 1; break;
        }
        String source = inTitle ? title : text;
        String street = latin(text.isEmpty() || !inTitle ? source.substring(0, m.start()) + " " + source.substring(m.end()) : text);
        if (street.isEmpty()) street = way(title + " " + text);
        return new Turn((int) Math.min(65535, v * scale), m.group(1) + " " + unit, street, arrival);
    }

    // The first match counts, so the longer phrases come first.
    private static final String[][] WAYS = {{"掉头", "U-turn"}, {"调头", "U-turn"}, {"环岛", "Roundabout"}, {"目的地", "Destination"},
            {"重新规划", "Rerouting"}, {"重新计算", "Rerouting"},
            {"向左急转|左急转", "Sharp left"}, {"向右急转|右急转", "Sharp right"},
            {"稍向左|向左前方|稍左", "Slight left"}, {"稍向右|向右前方|稍右", "Slight right"},
            {"靠左", "Keep left"}, {"靠右", "Keep right"}, {"左转", "Turn left"}, {"右转", "Turn right"},
            {"并入|汇入", "Merge"}, {"出口", "Exit"}, {"匝道", "Ramp"},
            {"东北", "Head northeast"}, {"西北", "Head northwest"}, {"东南", "Head southeast"}, {"西南", "Head southwest"},
            {"向东|朝东", "Head east"}, {"向西|朝西", "Head west"}, {"向南|朝南", "Head south"}, {"向北|朝北", "Head north"},
            {"直行|继续", "Straight"}};

    /** The direction in English when Google wrote it in Chinese, or "". */
    static String way(String s) {
        for (String[] w : WAYS) if (Pattern.compile(w[0]).matcher(s).find()) return w[1];
        return "";
    }

    private static String english(String s) {
        return s.replaceAll("(?:下午|晚上|中午)\\s*(\\d+:\\d+)", "$1 PM").replaceAll("(?:上午|凌晨|早上)\\s*(\\d+:\\d+)", "$1 AM")
                .replaceAll("(?:预计)?到达时间\\s*[：:]?\\s*", "Arrive ").replaceAll("\\s*分钟\\s*", " min ")
                .replaceAll("\\s*小时\\s*", " h ").replaceAll("\\s*公里\\s*", " km ").replaceAll("\\s*英里\\s*", " mi ").replaceAll("[·•]", "  ");
    }

    /** The gauge has ASCII letters only: drop accents, then the rest. */
    static String latin(String s) {
        return Normalizer.normalize(s, Normalizer.Form.NFKD).replaceAll("[^\\x20-\\x7E]", " ")
                .replaceAll("^[\\s,.:;/-]+|[\\s,.:;/-]+$", "").replaceAll("\\s{3,}", "  ").trim();
    }
}

import dev.roundgauge.map.Turn;

/** Checks how the text of the navigation notification is read. tools/test.sh runs it. */
public class TurnTest {
    private static int bad;

    private static void check(String title, String text, String subText, String want) {
        Turn t = Turn.parse(title, text, subText);
        String got = t == null ? "none" : t.meters + "|" + t.distance + "|" + t.street + "|" + t.arrival;
        if (got.equals(want)) return;
        bad++;
        System.out.println("got " + got + ", want " + want);
    }

    public static void main(String[] args) {
        check("向西前行", "", "到达时间：下午2:47", "65535|Head west||Arrive 2:47 PM"); // seen on a phone, before the first move
        check("300 米", "向右转，进入 Lombard St", "12 分钟 · 4.8 公里 · 14:27", "300|300 m|Lombard St|12 min  4.8 km  14:27");
        check("500 英尺", "左转", "到达时间：上午11:05", "152|500 ft|Turn left|Arrive 11:05 AM");
        check("0.3 英里", "Market St", "", "482|0.3 mi|Market St|");
        check("400 ft", "Turn right onto Van Ness Ave", "12 min · 4.8 mi", "121|400 ft|Turn right onto Van Ness Ave|12 min  4.8 mi");
        check("Head west", "", "", "65535|Head west||");
        check("Rerouting...", "", "", "65535|Rerouting||");
        check("", "", "", "none");
        if (bad > 0) System.exit(1);
        System.out.println("turns: all checks passed");
    }
}

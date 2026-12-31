#!/usr/bin/python3
"""Make the pictures of the README with the simulator. Run tools/test.sh once before. Needs ffmpeg and Pillow.
"""
import math
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, str(Path(__file__).resolve().parent))
from demo_drive import Drive, ROOT, ROUTE, TILES, position_message

N, FPS, SHOW, FACES = 466, 20, 360, 20
STEP = 1000 // FPS
CHANNELS = "speed rpm boost coolant volts gear fuel intake timing throttle airflow trans fl fr rl rr".split()
drive = Drive(ROUTE.read_text())


class Film:
    def __init__(self):
        self.lines, self.frames, self.tick = [], 0, 0

    def say(self, *line):
        self.lines.append(" ".join(map(str, line)))

    def car(self, speed, rpm, **more):
        values = {"speed": speed, "rpm": rpm, "boost": rpm / 60 - 20, "gear": min(10, 1 + speed // 24), "throttle": rpm / 80} | more
        for name, v in values.items():
            self.say("V", CHANNELS.index(name), f"{v:.2f}")

    def picture(self):
        self.say("P", STEP)
        self.frames += 1

    def road(self, seconds):
        """Position, the road and a home, as from the phone."""
        if self.tick % FPS == 0:
            lat, lon, heading, speed = drive.position(seconds)[:4]
            self.say("D", 1, position_message(lat, lon, heading, speed).hex())
            self.say("D", 5, drive.street(seconds).encode().hex())
            self.say("V", 0, f"{speed * 3.6:.0f}")
            if self.tick == 0:
                self.say("D", 8, position_message(37.8030, -122.4378, 0, 0)[:8].hex())
                for tile in TILES:
                    self.say("L", tile)
        self.tick += 1

    def swipe(self, each=lambda: None):
        for i in range(5):
            each()
            self.say("T", 1, 330 - 42 * i, 240)
            self.picture()
        self.say("T", 0, 160, 240)
        for _ in range(6):
            each()
            self.picture()

    def write(self, path, size=SHOW):
        out = subprocess.run([ROOT / "sim/out/sim", "stream"], input=("\n".join(self.lines) + "\n").encode(),
                             stdout=subprocess.PIPE, check=True).stdout
        assert len(out) == self.frames * N * N * 3, "The simulator stopped early"
        # A round glass with a metal rim; clear outside
        big = 4 * size
        rim, glass = Image.new("L", (big, big)), Image.new("L", (big, big))
        ImageDraw.Draw(rim).ellipse((0, 0, big - 1, big - 1), fill=255)
        ImageDraw.Draw(glass).ellipse((big * .022, big * .022, big * .978, big * .978), fill=255)
        rim, glass = rim.resize((size, size), Image.LANCZOS), glass.resize((size, size), Image.LANCZOS)
        metal = Image.linear_gradient("L").resize((size, size)).point(lambda v: 120 - v // 3)
        inside = round(size * .96)
        frames = []
        for i in range(self.frames):
            shot = Image.frombytes("RGB", (N, N), out[i * N * N * 3:(i + 1) * N * N * 3]).resize((inside, inside), Image.LANCZOS)
            page = Image.merge("RGB", (metal, metal, metal))
            screen = Image.new("RGB", (size, size))
            screen.paste(shot, ((size - inside) // 2,) * 2)
            page.paste(screen, mask=glass)
            page.putalpha(rim)
            frames.append(page)
        frames[0].save(path, save_all=True, append_images=frames[1:], duration=STEP, loop=0, quality=62, method=4)
        print(path.name, f"{len(frames)} frames, {path.stat().st_size / 1e6:.1f} MB")


def tour(film):
    """All faces, one swipe after the other."""
    t = 0

    def driving():
        nonlocal t
        t += 1 / FPS
        pull = (t % 4) / 4  # through a gear in 4 s
        speed = 70 + 45 * math.sin(t / 5) ** 2 + 6 * pull
        film.car(speed, 2600 + 3900 * pull)
        film.say("G", f"{0.6 * math.sin(t * 1.3):.2f}", f"{0.4 * math.cos(t * 1.9):.2f}")
        film.say("C", 10, 8 + int(t) // 60, int(t) % 60)
        film.road(drive.time_at(1500) + t)

    film.say("F", 0)
    for face in range(FACES):
        for _ in range(FPS * 5 // 4):
            driving()
            film.picture()
        film.swipe(driving)


def trip(film, meters, seconds, style):
    film.say("F", 8)
    film.say("M", style)
    start = drive.time_at(meters)
    for i in range(seconds * FPS):
        film.road(start + i / FPS)
        film.picture()


def sheet(path, shots, columns, each, names=()):
    """Round pictures side by side, with a name below. Clear outside, for light and dark pages."""
    gap, below = 12, 34 if names else 0
    rows = -(-len(shots) // columns)
    page = Image.new("RGBA", (columns * (each + gap) + gap, rows * (each + gap + below) + gap), "#7a808800")
    glass = Image.new("L", (4 * each, 4 * each))
    ImageDraw.Draw(glass).ellipse((2, 2, 4 * each - 3, 4 * each - 3), fill=255)
    glass = glass.resize((each, each), Image.LANCZOS)
    font = ImageFont.load_default(18)
    for i, shot in enumerate(shots):
        x, y = gap + i % columns * (each + gap), gap + i // columns * (each + gap + below)
        if i // columns == rows - 1:  # the last row in the middle
            x += (rows * columns - len(shots)) * (each + gap) // 2
        page.paste(shot.resize((each, each), Image.LANCZOS), (x, y), glass)
        if names:
            ImageDraw.Draw(page).text((x + each / 2, y + each + 8), names[i], "#7a8088", font, "ma")
    page.save(path, quality=88, method=6)
    print(path.name, f"{path.stat().st_size / 1e6:.1f} MB")


def tested(name):
    return Image.open(ROOT / f"sim/out/{name}.ppm")


def themes(path):
    names = re.findall(r'^\{"([^"]+)"', (ROOT / "main/themes.h").read_text(), re.M)
    film, shots = Film(), []
    film.say("F", 8)
    film.road(drive.time_at(1700))
    for i in range(len(names)):
        film.say("M", i)
        for _ in range(4):
            film.picture()
    out = subprocess.run([ROOT / "sim/out/sim", "stream"], input=("\n".join(film.lines) + "\n").encode(), stdout=subprocess.PIPE, check=True).stdout
    size = N * N * 3
    for i in range(len(names)):
        shots.append(Image.frombytes("RGB", (N, N), out[(4 * i + 3) * size:(4 * i + 4) * size]))
    sheet(path, shots, 5, 236, names)


def main():
    docs = ROOT / "docs"
    sheet(docs / "preview.webp", [tested(f"face{i}_live" if i != 8 else "map_night") for i in range(FACES)], 5, 300)
    sheet(docs / "moods.webp", [tested(n) for n in ("water_bend", "water_fast", "water_eyes", "water_sleep", "dial_tires")], 5, 300,
          ("In a bend", "Too fast", "Parked", "Parked for a minute", "The tires, at standstill"))
    sheet(docs / "navigation.webp", [tested(n) for n in ("map_lanes", "map_exit", "map_fast", "face16_us")], 4, 300,
          ("Too fast, and the lanes", "An exit", "An exit and its lanes", "The timer"))
    themes(docs / "themes.webp")

    def film(job):
        name, make = job
        f = Film()
        make(f)
        f.write(docs / f"{name}.webp", SHOW if name == "faces" else 280)

    with ThreadPoolExecutor(4) as pool:
        list(pool.map(film, (("faces", tour), ("map-night", lambda f: trip(f, 850, 12, 0)), ("map-vice", lambda f: trip(f, 1560, 12, 1)),
                             ("map-day", lambda f: trip(f, 2650, 12, 2)))))


if __name__ == "__main__":
    main()

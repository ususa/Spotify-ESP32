"""Genera la galería con datos ficticios. Uso: python docs/generar_vistas.py."""

from functools import lru_cache
from math import cos, pi, sin
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

OUTPUT = Path(__file__).parent / "simulacion"
WIDTH, HEIGHT = 320, 480
WHITE, GRAY, DIM = (240, 241, 245), (167, 174, 191), (126, 135, 154)
ALBUMS = (
    ("Luz de marea", "Isla de Cobre", (0.0, 0.68, 1.0)),
    ("Horizonte de ámbar", "Jardín Lento", (1.0, 0.48, 0.0)),
)


@lru_cache
def font(size, bold=False):
    options = ("segoeuib.ttf", "DejaVuSans-Bold.ttf") if bold else ("segoeui.ttf", "DejaVuSans.ttf")
    for name in options:
        for path in (name, str(Path("C:/Windows/Fonts") / name)):
            try:
                return ImageFont.truetype(path, size)
            except OSError:
                pass
    return ImageFont.load_default(size)


def text(draw, xy, value, size=17, color=WHITE, *, bold=False, anchor="lt"):
    draw.text(xy, value, fill=color, font=font(size, bold), anchor=anchor)


def mix(left, right, amount):
    return tuple(round(a + (b - a) * amount) for a, b in zip(left, right))


def palette(hue):
    return [tuple(round(base + span * channel) for channel in hue)
            for base, span in [(15, 12), (41, 17), (181, 54), (19, 14), (23, 18), (27, 21)]]


def waves(image, colors, phase, y, height, music=False):
    bg, _, _, *layers = colors
    centers = (7, 43, 79) if music else (28, 49, 70)
    boundaries = []
    for x in range(0, WIDTH, 2):
        column = []
        for i, center in enumerate(centers):
            drift = (-phase if i == 1 else phase) + i * 1.4
            profile = sin(x * (0.021 + i * 0.003) + drift) + 0.28 * sin(x * 0.043 - drift)
            column.append(int(height * center / 100 + profile * height * 0.08))
        boundaries.append(column)

    area = bytearray()
    for row in range(height):
        opacity = (min(208 - min(max(row - 276, 0), 60), row * 16, (height - 1 - row) * 18)
                   if music else min(16, row, height - 1 - row) * 16) / 256
        shades = [bytes(c) * 2 for c in (bg, *(mix(bg, ink, opacity) for ink in layers))]
        area.extend(b"".join(shades[3 if row >= c else 2 if row >= b else int(row >= a)]
                             for a, b, c in boundaries))
    image.paste(Image.frombytes("RGB", (WIDTH, height), area), (0, y))


@lru_cache
def cover(index):
    base, light = [((20, 41, 92), (114, 244, 224)), ((96, 29, 43), (249, 189, 91))][index]
    art = Image.new("RGB", (154, 154))
    draw = ImageDraw.Draw(art)
    for y in range(154):
        draw.line((0, y, 154, y), fill=mix(base, light, y / 154 * 0.65))
    for circle in range(11):
        x = 77 + round(16 * cos(circle * 0.4 + index))
        y = 66 + round(8 * sin(circle * 0.4))
        r = 14 + circle * 5
        draw.ellipse((x-r, y-r, x+r, y+r), outline=mix(light, base, circle / 17), width=2)
    for i in range(4):
        points = [(0, 154)] + [(x, 103 + 13 * i + 11 * sin(x * .07 + i + index))
                               for x in range(155)] + [(154, 154)]
        draw.polygon(points, fill=mix(base, light, .22 + i * .16))
    text(draw, (8, 9), ("LUZ DE MAREA", "HORIZONTE DE ÁMBAR")[index], 10, bold=True)
    return art


def screen(view="Música", index=0, colors=None, phase=0., progress=.37):
    title, artist, hue = ALBUMS[index]
    colors = colors or palette(hue)
    bg, line, accent, *_ = colors
    image = Image.new("RGB", (WIDTH, HEIGHT), bg)
    if view == "Música":
        waves(image, colors, phase, 0, HEIGHT, music=True)
        image.paste(cover(index), (83, 70))
    elif view == "Letra":
        waves(image, colors, phase, 365, 76)
    else:
        sides = image.copy()
        waves(sides, colors, phase, 155, 284)
        for x in (0, 304):
            image.paste(sides.crop((x, 155, x + 16, 439)), (x, 155))
    draw = ImageDraw.Draw(image)
    text(draw, (22, 16), "Spotify" if view == "Música" else view, 24, bold=True)
    text(draw, (299, 21), "19:20", 17, anchor="rt")
    for radius in (5, 9):
        draw.arc((228-radius, 34-radius, 228+radius, 34+radius), 220, 320, fill=(137, 229, 187), width=2)
    draw.ellipse((227, 33, 229, 35), fill=(137, 229, 187))
    draw.line((22, 44, 297, 44), fill=line)
    draw.line((22, 446, 297, 446), fill=line)
    for x, name in zip((62, 160, 258), ("Música", "Letra", "Artista")):
        text(draw, (x, 456), name, color=WHITE if view == name else DIM, anchor="mt")
        if view == name:
            draw.line((x - 12, 475, x + 12, 475), fill=accent)

    if view == "Música":
        text(draw, (22, 241), title, 24, bold=True)
        text(draw, (22, 266), artist, color=GRAY)
        draw.ellipse((23, 323, 27, 327), fill=accent)
        draw.line((27, 325, 27, 317, 31, 319), fill=accent)
        text(draw, (43, 316), "Las luces dibujan el mar", color=GRAY)
        draw.line(((290, 320), (294, 324), (290, 328)), fill=DIM, width=1)
        draw.rounded_rectangle((22, 344, 297, 348), 2, fill=line)
        draw.rounded_rectangle((22, 344, 22 + int(275 * progress), 348), 2, fill=accent)
        seconds = int(progress * 244)
        text(draw, (22, 353), f"{seconds // 60}:{seconds % 60:02d}", color=GRAY)
        text(draw, (298, 353), "4:04", color=GRAY, anchor="rt")
        draw.ellipse((138, 372, 182, 416), fill=accent)
        for x in (153, 162):
            draw.rounded_rectangle((x, 385, x + 4, 402), 1, fill=bg)
        draw.rectangle((86, 387, 87, 400), fill=accent)
        draw.polygon(((89, 394), (101, 387), (101, 401)), fill=accent)
        draw.rectangle((232, 387, 233, 400), fill=accent)
        draw.polygon(((231, 394), (219, 387), (219, 401)), fill=accent)
        draw.line(((25, 388), (32, 388), (39, 399), (44, 399)), fill=GRAY, width=2)
        draw.line(((25, 399), (32, 399), (39, 388), (44, 388)), fill=GRAY, width=2)
        draw.rounded_rectangle((277, 388, 293, 399), 3, outline=GRAY)
        draw.polygon(((291, 386), (296, 388), (291, 391)), fill=GRAY)
        text(draw, (27, 424), "VOL", color=DIM)
        draw.rounded_rectangle((83, 429, 249, 432), 2, fill=line)
        draw.rounded_rectangle((83, 429, 183, 432), 2, fill=accent)
        draw.ellipse((180, 428, 186, 434), fill=WHITE)
        text(draw, (289, 424), "60%", anchor="rt")
    elif view == "Letra":
        text(draw, (22, 83), title, 24, bold=True)
        text(draw, (22, 108), artist, color=GRAY)
        draw.line((22, 138, 297, 138), fill=line)
        text(draw, (32, 176), "A lo lejos cae la tarde", color=DIM)
        draw.rounded_rectangle((22, 240, 24, 284), 1, fill=accent)
        text(draw, (35, 239), "Las luces dibujan", 24, bold=True)
        text(draw, (35, 264), "el mar", 24, bold=True)
        text(draw, (32, 334), "Y la noche aprende a brillar", color=GRAY)
    else:
        text(draw, (22, 81), artist, 34, bold=True)
        text(draw, (22, 145), title, color=GRAY)
        draw.line((22, 190, 297, 190), fill=line)
        text(draw, (22, 206), "Géneros", color=accent, bold=True)
        text(draw, (22, 228), "Electrónica · Ambient")
        text(draw, (22, 272), "Biografía", color=accent, bold=True)
        for i, row in enumerate(("Proyecto ficticio de música", "electrónica inspirado en los", "paisajes de la costa.")):
            text(draw, (35, 295 + 17 * i), row, 16)
    return image


def animation():
    frames = []
    phases = [
        ("01", "Detectar la pista", "La placa consulta Spotify", "y detecta la pista nueva."),
        ("02", "Mostrar la portada", "La imagen nueva se dibuja", "en cuanto llega."),
        ("03", "Fundir los colores", "El fondo, la barra y los", "botones cambian de tono."),
        ("04", "Mantener las olas", "La animación sigue", "durante el cambio."),
    ]
    first, second = [palette(a[2]) for a in ALBUMS]
    for n in range(80):
        step = 0 if n < 24 else 1 if n < 32 else 2 if n < 46 else 3
        t = min(1, max(0, (n - 30) / 13))
        if n >= 66:
            step = 2 if n < 78 else 3
            t = 1 - (n - 66) / 13
        smooth = t * t * (3 - 2 * t)
        colors = [mix(a, b, smooth) for a, b in zip(first, second)]
        index = int(24 <= n < 66)
        frame = Image.new("RGB", (638, 436), (13, 18, 29))
        draw = ImageDraw.Draw(frame)
        draw.rounded_rectangle((14, 13, 274, 421), 14, fill=(25, 35, 48), outline=(58, 71, 88))
        frame.paste(screen(index=index, colors=colors, phase=n * 2 * pi / 80,
                           progress=.36 + n / 900).resize((248, 372), Image.Resampling.LANCZOS), (20, 30))
        text(draw, (299, 33), "El cambio por dentro", 26, bold=True)
        text(draw, (300, 70), "Demostración · datos ficticios", 15, GRAY)
        for i, (number, label, note_a, note_b) in enumerate(phases):
            y = 112 + i * 70
            ink = colors[2] if step == i else GRAY
            draw.line((300, y, 610, y), fill=(47, 61, 78))
            text(draw, (301, y + 12), number, 15, ink, bold=True)
            text(draw, (338, y + 10), label, 19, WHITE if step == i else GRAY, bold=True)
            text(draw, (338, y + 33), note_a, 14, GRAY)
            text(draw, (338, y + 50), note_b, 14, GRAY)
        for i, color in enumerate(colors):
            draw.rounded_rectangle((301 + 29 * i, 401, 322 + 29 * i, 414), 3, fill=color, outline=(61, 72, 89))
        frames.append(frame)
    frames[0].save(OUTPUT / "transicion.gif", save_all=True, append_images=frames[1:],
                   duration=100, loop=0, optimize=True)
    frames[38].save(OUTPUT / "transicion.png", optimize=True)


if __name__ == "__main__":
    OUTPUT.mkdir(parents=True, exist_ok=True)
    for view, file in (("Música", "musica"), ("Letra", "letra"), ("Artista", "artista")):
        screen(view).save(OUTPUT / (file + ".png"), optimize=True)
    animation()

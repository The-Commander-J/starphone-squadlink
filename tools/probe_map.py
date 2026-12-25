#!/usr/bin/env python3
"""Draws a probe file (Squad Link settings: "Umgebung aufzeichnen (Test)") as a north-up map.

Usage: probe_map.py umgebung-....csv [out.png] [range_m]

Each reference becomes its base form's bounding box, scaled and turned by its Z angle, coloured by type and shaded
by height relative to the player (darker lower, lighter higher). Bethesda Z angles turn clockwise seen from above,
with 0 facing north (+Y).
"""
import csv, math, sys
from PIL import Image, ImageDraw, ImageFont

TYPE_COL = {  # outline colours by base form type
    'STAT': (110, 150, 130), 'SCOL': (110, 150, 130), 'PKIN': (110, 150, 130), 'MSTT': (120, 140, 160),
    'DOOR': (240, 200, 70), 'CONT': (90, 170, 230), 'TERM': (170, 120, 230), 'FURN': (200, 140, 90),
    'ACTI': (200, 200, 200), 'FLOR': (90, 190, 90), 'LIGH': (90, 90, 60), 'MISC': (150, 150, 150),
    'NPC_': (255, 255, 255), 'GBFM': (230, 120, 120),
}


def main():
    src = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else src.rsplit('.', 1)[0] + '.png'
    rng = float(sys.argv[3]) if len(sys.argv) > 3 else 60.0
    head, rows = [], []
    with open(src, encoding='utf-8', errors='replace') as f:
        lines = [l for l in f]
    head = [l.strip() for l in lines if l.startswith('#')]
    rows = list(csv.DictReader([l for l in lines if not l.startswith('#')]))
    player_az = 0.0
    for h in head:
        if h.startswith('# player'):
            player_az = float(h.split('angle')[1].split()[2])
    W = H = 1400
    S = W / (2 * rng)
    im = Image.new('RGB', (W, H + 140), (14, 22, 19))
    d = ImageDraw.Draw(im, 'RGBA')
    try:
        font = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 13)
    except OSError:
        font = ImageFont.load_default()

    def P(x, y):
        return W / 2 + x * S, H / 2 - y * S

    for m in range(-int(rng), int(rng) + 1, 10):  # 10 m grid
        d.line([P(m, -rng), P(m, rng)], fill=(40, 70, 58), width=1)
        d.line([P(-rng, m), P(rng, m)], fill=(40, 70, 58), width=1)
    # big things first, small on top
    def area(r):
        try:
            return (float(r['maxx']) - float(r['minx'])) * (float(r['maxy']) - float(r['miny'])) * float(r['scale']) ** 2
        except ValueError:
            return 0
    rows.sort(key=area, reverse=True)
    labels = []
    for r in rows:
        try:
            x, y, z = float(r['dx']), float(r['dy']), float(r['dz'])
            az, sc = float(r['az']), float(r['scale']) or 1.0
            x0, y0, x1, y1 = (float(r[k]) * sc for k in ('minx', 'miny', 'maxx', 'maxy'))
        except ValueError:
            continue
        if r.get('disabled') == '1' or abs(x) > rng * 1.2 or abs(y) > rng * 1.2:
            continue
        c, s_ = math.cos(az), math.sin(az)
        pts = []
        for lx, ly in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
            # clockwise turn by az (seen from above)
            pts.append(P(x + lx * c + ly * s_, y - lx * s_ + ly * c))
        t = r['type']
        col = TYPE_COL.get(t, (100, 110, 105))
        shade = max(-1.0, min(1.0, z / 6.0))
        g = int(34 + 30 * shade)
        fill = (g, g + 14, g + 8, 110) if t in ('STAT', 'SCOL', 'PKIN', 'MSTT') else (col[0], col[1], col[2], 60)
        if (x1 - x0) * S < 1.5 and (y1 - y0) * S < 1.5:
            px, py = P(x, y)
            d.ellipse([px - 2, py - 2, px + 2, py + 2], fill=col)
        else:
            d.polygon(pts, fill=fill, outline=col)
        if r['name'] and t in ('DOOR', 'CONT', 'TERM', 'FURN', 'ACTI', 'NPC_'):
            labels.append((P(x, y), r['name'], col))
    for (px, py), name, col in labels:
        d.text((px + 4, py - 6), name[:24], font=font, fill=col)
    # the player: an arrow in the view direction
    px, py = P(0, 0)
    a = player_az
    tip = (px + 14 * math.sin(a), py - 14 * math.cos(a))
    l = (px + 9 * math.sin(a + 2.5), py - 9 * math.cos(a + 2.5))
    rr = (px + 9 * math.sin(a - 2.5), py - 9 * math.cos(a - 2.5))
    d.polygon([tip, l, (px, py), rr], fill=(255, 255, 255))
    y = H + 10
    for h in head:
        d.text((12, y), h, font=font, fill=(170, 190, 180))
        y += 18
    d.text((12, y), f'{len(rows)} references, grid 10 m, north up', font=font, fill=(170, 190, 180))
    im.save(out)
    print(out)


if __name__ == '__main__':
    main()

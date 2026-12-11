"""Draws a converted Page with Pillow, for inspection and comparison with Chromium's
screenshot. Glyphs come from the Liberation files at round(size) px, each placed at its
advance origin as the client does (PROTOCOL.md 8.3); this is not the Windows 98 renderer.
"""
from PIL import Image, ImageDraw, ImageFont

# the faces the Win32 client declares (docs/clients/win32.md): 1-4 Arial, 5-8 Times New
# Roman, 9-12 Courier New; style bit 0 bold, bit 1 italic
CLIENT_FACES = {1 + 4 * k + s: (fam, s) for k, fam in enumerate(("Arial", "Times New Roman", "Courier New"))
                for s in range(4)}
LIB = {"Arial": "Sans", "Times New Roman": "Serif", "Courier New": "Mono"}


def liberation_path(fonts, face_id):
    fam, s = CLIENT_FACES[face_id]
    suffix = ("Bold" if s & 1 else "") + ("Italic" if s & 2 else "")
    return fonts.files[f"Liberation{LIB[fam]}" + ("-" + suffix if suffix else "")]


def unpack(w, h, data, fmt, palette):
    import numpy as np
    bpp = {1: 8, 2: 16, 3: 16, 4: 24}[fmt]
    stride = (w * bpp + 31) // 32 * 4
    rows = np.frombuffer(data, dtype=np.uint8).reshape(h, stride)
    if fmt == 4:
        return Image.fromarray(rows[:, :w * 3].reshape(h, w, 3)[..., ::-1].copy())
    if fmt == 1:
        pal = np.array(palette, dtype=np.uint8)
        return Image.fromarray(pal[rows[:, :w]])
    v = rows[:, :w * 2].copy().view("<u2").astype(np.uint32)
    if fmt == 2:
        r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
        rgb = [r << 3, g << 3, b << 3]
    else:
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        rgb = [r << 3, g << 2, b << 3]
    return Image.fromarray(np.stack(rgb, axis=-1).astype(np.uint8))


def render(page, fonts, fmt=4, palette=(), height=None):
    w = max(1, page.w // 64)
    h = height or max(1, page.h // 64)
    img = Image.new("RGB", (w, h), page.bg)
    cache = {}
    for o in page.objects:
        layer = img
        if o.get("clip"):
            clx, cly, clw, clh = (v / 64 for v in o["clip"])
            layer = Image.new("RGB", img.size)
            layer.paste(img)
        d = ImageDraw.Draw(layer)
        rect = d.rectangle
        d.rectangle = lambda xy, fill: rect(xy, fill=fill) if xy[2] >= xy[0] and xy[3] >= xy[1] else None
        if o["op"] == 0x0301:
            x, y, bw, bh = (v / 64 for v in o["bounds"])
            if o["flags"] & 1:
                d.rectangle([x, y, x + bw - 1, y + bh - 1], fill=o["fill"])
            (tw, _, tc), (rw, _, rc), (bw_, _, bc), (lw, _, lc) = [(b[0] / 64, b[1], b[2]) for b in o["borders"]]
            if tw: d.rectangle([x, y, x + bw - 1, y + tw - 1], fill=tc)
            if bw_: d.rectangle([x, y + bh - bw_, x + bw - 1, y + bh - 1], fill=bc)
            if lw: d.rectangle([x, y, x + lw - 1, y + bh - 1], fill=lc)
            if rw: d.rectangle([x + bw - rw, y, x + bw - 1, y + bh - 1], fill=rc)
        elif o["op"] == 0x0302:
            face, size, _, deco = page.fonts[o["font_id"]]
            key = (face, round(size / 64))
            if key not in cache:
                cache[key] = ImageFont.truetype(liberation_path(fonts, face), max(1, key[1]))
            f = cache[key]
            x, base = o["x"] / 64, o["baseline"] / 64
            for ch, a in zip(o["text"].decode("cp1252"), o["advances"]):
                d.text((round(x), round(base)), ch, font=f, fill=o["color"], anchor="ls")
                x += a / 64
            if deco & 1:
                d.line([o["x"] / 64, base + 1, x, base + 1], fill=o["color"])
        elif o["op"] == 0x0303:
            c = page.images[o["image_id"]].candidate
            if c is None:           # not captured (D-137 U6): drawn as a placeholder by a client
                continue
            x, y = o["dest"][0] // 64, o["dest"][1] // 64
            layer.paste(unpack(c.width, c.height, c.data(0), c.fmt, palette), (x, y))
        if layer is not img:
            img.paste(layer.crop((round(clx), round(cly), round(clx + clw), round(cly + clh))), (round(clx), round(cly)))
    return img

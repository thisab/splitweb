"""Stand-in 8-bit palette for the reference client.

A client sends, in the PALETTE capability (PROTOCOL.md §5.4), the colors its display
actually shows for each PAL8 index. The reference client has no hardware palette to
read, so it sends this one, shaped like a typical 256-color desktop palette: 20 static
colors (10 at each end), a 6x6x6 color cube and 20 extra grays. The protocol only
requires that the server dither to exactly the palette the client sent.
"""

STATIC_LOW = [(0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0), (0, 0, 128),
              (128, 0, 128), (0, 128, 128), (192, 192, 192), (192, 220, 192), (166, 202, 240)]
STATIC_HIGH = [(255, 251, 240), (160, 160, 164), (128, 128, 128), (255, 0, 0), (0, 255, 0),
               (255, 255, 0), (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255)]
CUBE_LEVELS = (0, 51, 102, 153, 204, 255)


def standin_palette():
    cube = [(r, g, b) for r in CUBE_LEVELS for g in CUBE_LEVELS for b in CUBE_LEVELS]
    grays = [(v, v, v) for v in (round(i * 256 / 21) for i in range(1, 21))]
    pal = STATIC_LOW + cube + grays + STATIC_HIGH
    assert len(pal) == 256
    return pal

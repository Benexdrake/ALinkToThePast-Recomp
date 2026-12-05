# Erzeugt src/alttp_bg_gfx.h aus Background.png: Seitenflaechen (71 px) eines 398x224-Rahmens.
import sys
from PIL import Image
src, out = sys.argv[1], sys.argv[2]
W, H, S = 398, 224, 71
im = Image.open(src).convert("RGB").resize((W, H), Image.BOX)
px = im.load()
with open(out, "w") as f:
    f.write("/* generiert von tools/gen_bg.py aus Background.png */\n#include <stdint.h>\n")
    f.write("#define BG_SIDE_W %d\n#define BG_H %d\n" % (S, H))
    for name, x0 in (("kBgLeft", 0), ("kBgRight", W - S)):
        f.write("static const uint32_t %s[BG_H * BG_SIDE_W] = {\n" % name)
        vals = []
        for y in range(H):
            for x in range(S):
                r, g, b = px[x0 + x, y]
                vals.append("0x%02X%02X%02X" % (r, g, b))
        for i in range(0, len(vals), 16):
            f.write(",".join(vals[i:i+16]) + ",\n")
        f.write("};\n")

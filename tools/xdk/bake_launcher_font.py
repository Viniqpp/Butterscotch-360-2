# Bakes the launcher's Metro-style font (Segoe UI, as on the Xbox 360 dashboard) from the
# font installed on this PC into launcher/font.png + font.txt at packaging time. The font
# is not redistributable, so the result goes to dist/ only, never into the repo. Without
# it the launcher falls back to its built-in pixel font.
# Usage: python tools/xdk/bake_launcher_font.py <dist launcher dir> [font.ttf]
import os, sys
from PIL import Image, ImageDraw, ImageFont

SIZE = 48  # px; the launcher scales it down


def main(out_dir, font_path=r"C:\Windows\Fonts\segoeuil.ttf"):
    if not os.path.exists(font_path):
        font_path = r"C:\Windows\Fonts\segoeui.ttf"
    if not os.path.exists(font_path):
        print("Segoe UI not installed; the launcher keeps its pixel font")
        return
    font = ImageFont.truetype(font_path, SIZE)
    ascent, descent = font.getmetrics()
    line = ascent + descent
    cell_w, cols = SIZE + 8, 16
    rows = (127 - 32 + cols - 1) // cols
    atlas = Image.new("RGBA", (cell_w * cols, line * rows), (255, 255, 255, 0))
    draw = ImageDraw.Draw(atlas)
    lines = ["%d %d" % (SIZE, line)]
    for code in range(32, 127):
        k = code - 32
        x, y = (k % cols) * cell_w, (k // cols) * line
        ch = chr(code)
        draw.text((x + 2, y), ch, font=font, fill=(255, 255, 255, 255))
        advance = font.getlength(ch)
        lines.append("%d %d %d %d %d %.2f" % (code, x, y, cell_w, line, advance))
    os.makedirs(out_dir, exist_ok=True)
    atlas.save(os.path.join(out_dir, "font.png"))
    open(os.path.join(out_dir, "font.txt"), "w").write("\n".join(lines) + "\n")
    print("baked %s at %dpx into %s" % (os.path.basename(font_path), SIZE, out_dir))


if __name__ == "__main__":
    main(*sys.argv[1:])

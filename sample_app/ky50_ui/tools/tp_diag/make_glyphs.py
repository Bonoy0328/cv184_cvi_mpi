"""Compile only the glyphs used on the diagnostic page, using the UI's Noto font."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

text = Path("page.c").read_text()
chars = sorted(set(c for c in text if ord(c) >= 128) | {chr(n) for n in range(32, 127)})
print("/* Noto Sans CJK SC, SIL OFL 1.1. See FONT-LICENSE.txt. */")
print("struct glyph { const char *utf8; unsigned width, offset; };")
for size, weight in [(19, "Regular"), (25, "Bold")]:
    font = ImageFont.truetype(f"/usr/share/fonts/opentype/noto/NotoSansCJK-{weight}.ttc", size, index=2)
    data = []
    print(f"static const struct glyph glyphs_{size}[] = {{")
    for char in chars:
        width = font.getsize(char)[0] if hasattr(font, "getsize") else font.getbbox(char)[2]
        bitmap = Image.new("L", (width, size + 6))
        ImageDraw.Draw(bitmap).text((0, -(size // 4)), char, fill=255, font=font)
        literal = "".join(f"\\x{byte:02x}" for byte in char.encode())
        print(f'    {{"{literal}", {width}, {len(data)}}},')
        data.extend(bitmap.tobytes())
    print("};")
    print(f"static const unsigned char alpha_{size}[] = {{")
    for start in range(0, len(data), 40):
        print(",".join(map(str, data[start:start + 40])) + ",")
    print("};")

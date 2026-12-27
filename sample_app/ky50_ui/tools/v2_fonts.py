#!/usr/bin/env python3
"""Build KY50 V2 auxiliary LVGL fonts with the handoff's metrics and encoding."""
from pathlib import Path
import re
from PIL import ImageFont

base = Path(__file__).resolve().parents[1]
v2 = base/'ui_v2'
sources = [base/f for f in ['ui.c','user_ui.c','eth_ui.c','wlan_ui.c','upgrade_ui.c',
                             'ports_ui.c','factory_io.c','access.c','factory_ports.c','sip_ui.c','ui_theme.c']]
sources.extend(v2/f for f in ['screens.c','history.c','people.inc'])
source = ''.join(f.read_text() for f in sources)
characters = set(re.findall(r'[\u3000-\u303f\u4e00-\u9fff\uff00-\uffef]',source))
characters.update(chr(i) for i in range(32,127))
original = (v2/'qingyu/fonts.c').read_text()
out = ['/* Generated with tools/v2_fonts.py. Noto Sans CJK SC, SIL OFL-1.1. */']
for size in (16,19,23,30):
    chars = characters.copy()
    if size!=16:
        codes = re.search(r'ff%d_list\[\]=\{([^}]+)'%size,original).group(1)
        chars.difference_update(chr(int(x)+32) for x in codes.split(','))
    chars = sorted(chars)
    font = ImageFont.truetype('/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc',size,index=2)
    head = f'extra{size}'
    pixels, entries = [], ['{0}']
    for ch in chars:
        mask,offset = font.getmask2(ch,mode='L')
        w,h = mask.size
        entries.append('{.bitmap_index=%d,.adv_w=%d,.box_w=%d,.box_h=%d,.ofs_x=%d,.ofs_y=%d}'%
                       (len(pixels),round(16*font.getlength(ch)) if hasattr(font,"getlength") else 16*font.getsize(ch)[0],w,h,offset[0],font.getmetrics()[0]-offset[1]-h))
        values = [x>>4 for x in mask]+[0]
        pixels.extend((x<<4)+y for x,y in zip(values[0::2],values[1::2]))
    out.append('static const uint8_t '+head+'_data[]={')
    out.extend(','.join(map(str,pixels[i:i+24]))+',' for i in range(0,len(pixels),24))
    out.append('};\nstatic const lv_font_fmt_txt_glyph_dsc_t '+head+'_glyphs[]={\n'+',\n'.join(entries)+'};')
    out.append('static const uint16_t '+head+'_list[]={'+','.join(str(ord(c)-32) for c in chars)+'};')
    out.append(f'''static const lv_font_fmt_txt_cmap_t {head}_map[]={{
    {{.range_start=32,.range_length={ord(chars[-1])-31},.glyph_id_start=1,.unicode_list={head}_list,
     .list_length={len(chars)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}}
}};
static const lv_font_fmt_txt_dsc_t {head}_desc={{
    .glyph_bitmap={head}_data,.glyph_dsc={head}_glyphs,.cmaps={head}_map,.cmap_num=1,.bpp=4
}};
const lv_font_t ky_extra_{size}={{
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height={round(size*1.35)},.base_line={round(size*.29)},.static_bitmap=1,.dsc=&{head}_desc,
    .fallback=&ky50_font_{16 if size==16 else 20 if size==19 else 24}
}};''')
(v2/'extra_fonts.inc').write_text('\n'.join(out)+'\n')

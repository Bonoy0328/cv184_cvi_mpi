/* V2 uses the handoff font first, with same-size Medium glyphs for device text. */
#include "lvgl.h"
extern const uint8_t ky50_extra_bitmap[];
#include "extra_fonts.inc"
#define KY50_QY_FALLBACK
#include "qingyu/fonts.c"

#define STRINGIFY_(n) #n
#define STRINGIFY(n) STRINGIFY_(n)
__asm__(".pushsection .rodata.ky50_font_bitmap,\"a\"\n"
        ".balign 4\nky50_extra_bitmap:\n"
        ".incbin \"ui_v2/extra_fonts.bin\"\n"
        ".if (. - ky50_extra_bitmap) != " STRINGIFY(KY50_FONT_BYTES) "\n"
        ".error \"Regenerate V2 fonts with tools/v2_fonts.py\"\n.endif\n.popsection\n");

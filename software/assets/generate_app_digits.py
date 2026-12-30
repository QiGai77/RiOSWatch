"""Generate a small LVGL 9.4 native 4bpp numeral font from its bundled OFL font.
Requires Pillow, no external download. The font and generated subset are OFL-1.1.
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont
root=Path(__file__).resolve().parents[1]
ttf=root/'third_party/lvgl/tests/src/test_files/fonts/Montserrat-Bold.ttf'
font=ImageFont.truetype(str(ttf),88)
chars='%-.:0123456789'
chars=''.join(sorted(set(chars)))
bitmap=bytearray()
glyphs=[(0,0,0,0,0,0)]
for char in chars:
    # Baseline anchored bbox. LVGL ofs_y is baseline to glyph bottom, positive above.
    left,top,right,bottom=font.getbbox(char,anchor='ls')
    w,h=right-left,bottom-top
    im=Image.new('L',(w,h))
    ImageDraw.Draw(im).text((-left,-top),char,font=font,fill=255,anchor='ls')
    data=[(q+8)//17 for q in im.getdata()]
    if len(data)%2:data.append(0)
    offset=len(bitmap)
    bitmap.extend((data[i]<<4)|data[i+1] for i in range(0,len(data),2))
    glyphs.append((offset,round(font.getlength(char)*16),w,h,left,-bottom))
asc,desc=font.getmetrics()
lines=['#pragma once',
 '// Generated native font subset from Montserrat-Bold.ttf bundled in official LVGL v9.4.0.',
 '// Copyright 2011 The Montserrat Project Authors. SIL OFL-1.1; see assets/rio_app_digits-OFL.txt.',
 '#include "lvgl.h"',
 '#include <stdint.h>',
 'namespace rio_digits {',
 'static LV_ATTRIBUTE_LARGE_CONST const uint8_t bitmap[] = {']
for i in range(0,len(bitmap),20):lines.append('    '+','.join(f'0x{x:02x}' for x in bitmap[i:i+20])+',')
lines += ['};','static const lv_font_fmt_txt_glyph_dsc_t glyphs[] = {']
for g in glyphs:lines.append('    {'+', '.join(map(str,g))+'},')
start=ord(chars[0]);end=ord(chars[-1])
lines += ['};', 'static const uint16_t ranges[] = {'+', '.join(str(ord(c)-start) for c in chars)+'};',
 f'static const lv_font_fmt_txt_cmap_t cmap[] = {{{{{start},{end-start+1},1,ranges,nullptr,{len(chars)},LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}}}};',
 'static const lv_font_fmt_txt_dsc_t dsc = [] {',
 '  lv_font_fmt_txt_dsc_t d{}; d.glyph_bitmap=bitmap; d.glyph_dsc=glyphs; d.cmaps=cmap;',
 '  d.cmap_num=1; d.bpp=4; d.bitmap_format=LV_FONT_FMT_TXT_PLAIN; return d;',
 '}();',
 'static const lv_font_t font = [] {',
 '  lv_font_t f{}; f.get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt; f.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt;',
 f'  f.line_height={asc+desc}; f.base_line={desc}; f.subpx=LV_FONT_SUBPX_NONE; f.dsc=&dsc; return f;',
 '}();', '} // namespace rio_digits','']
(root/'src/apps/rio_app_digits.h').write_text('\n'.join(lines),encoding='utf-8')
print(f'{len(chars)} glyphs, {len(bitmap)} bitmap bytes')

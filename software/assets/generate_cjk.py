"""Convert the existing R11 OFL NotoSansSC bitmap subset to LVGL native 2bpp.
Usage: python generate_cjk.py /path/to/oriole/Oriole/src/agent_font.cpp
No online assets or font converter required. The generated C is standalone.
"""
from pathlib import Path
from PIL import Image
import re, sys
src=Path(sys.argv[1]).read_text(encoding='utf-8')
root=Path(__file__).resolve().parent
bits=list(map(int,re.findall(r'\d+',re.search(r'agent_cn20_bits\[\]\s*=\s*\{(.*?)\};',src,re.S).group(1))))
codes=list(map(int,re.findall(r'\d+',re.search(r'agent_cn20_codes\[\]\s*=\s*\{(.*?)\};',src,re.S).group(1))))
glyphs=re.findall(r'\{(\d+),\s*(\d+),\s*(-?\d+),\s*(-?\d+),\s*(\d+),\s*agent_cn20_bits\s*\+\s*(\d+),\s*agent_cn20_ext\s*\+\s*(\d+)\}',src)
assert len(codes)==len(glyphs)==3880
# Avoid duplicating ASCII, which remains in the accepted Montserrat primary font.
out=bytearray(); rows=['{0}']; cps=[]
for cp, row in zip(codes,glyphs):
 if cp<127:continue
 w,h,ox,oy,adv,bo,eo=map(int,row)
 if not w or not h: continue
 stride=(w+1)//2
 px=[((bits[bo+y*stride+x//2]>>(4 if x%2==0 else 0))&15)*17 for y in range(h) for x in range(w)]
 im=Image.new('L',(w,h)); im.putdata(px)
 ww=max(1,round(w*.8));hh=max(1,round(h*.8)); im=im.resize((ww,hh),Image.Resampling.LANCZOS)
 q=[round(v/85) for v in im.getdata()]; q+=([0]*((-len(q))%4))
 rows.append(f'{{.bitmap_index={len(out)},.adv_w={round(adv*.8*16)},.box_w={ww},.box_h={hh},.ofs_x={round(ox*.8)},.ofs_y={round((24-oy-h)*.8)}}}')
 out.extend((q[i]<<6)|(q[i+1]<<4)|(q[i+2]<<2)|q[i+3] for i in range(0,len(q),4));cps.append(cp)
assert len(out)<230000 and all(c in cps for c in map(ord,'你好，正在处理任务'))
base=cps[0];offsets=[v-base for v in cps]; assert offsets[-1] <65535
fmt=lambda v,n: '\n'.join('  '+','.join(map(str,v[i:i+n]))+',' for i in range(0,len(v),n))
c='''// RiOS CJK bitmap subset derived from OFL NotoSansSC (original R11 asset).
// See NotoSansSC-OFL.txt. No reserved font name used for this derivative.
#include "lvgl.h"
static const uint8_t bitmap[]={\n'''+fmt(out,24)+'\n};\nstatic const lv_font_fmt_txt_glyph_dsc_t glyphs[]={\n'+',\n'.join(rows)+'''\n};\nstatic const uint16_t unicodes[]={\n'''+fmt(offsets,16)+f'''\n}};\nstatic const lv_font_fmt_txt_cmap_t cmap={{.range_start={base},.range_length={offsets[-1]+1},.glyph_id_start=1,.unicode_list=unicodes,.glyph_id_ofs_list=0,.list_length={len(cps)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY}};
static const lv_font_fmt_txt_dsc_t desc={{.glyph_bitmap=bitmap,.glyph_dsc=glyphs,.cmaps=&cmap,.kern_dsc=0,.kern_scale=0,.cmap_num=1,.bpp=2,.kern_classes=0,.bitmap_format=LV_FONT_FMT_TXT_PLAIN,.stride=0}};
const lv_font_t rio_font_cjk={{.get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,.line_height=24,.base_line=5,.subpx=LV_FONT_SUBPX_NONE,.underline_position=-1,.underline_thickness=1,.dsc=&desc,
#if LV_FONT_SOURCE_HAN_SANS_SC_16_CJK
.fallback=&lv_font_source_han_sans_sc_16_cjk,
#endif
}};
'''
(root/'rio_font_cjk.c').write_text(c,encoding='utf-8')
print(f'{len(cps)} non-ASCII glyphs; {len(out)} bitmap bytes; estimated {len(out)+len(cps)*10+128} bytes with descriptors')

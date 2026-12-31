"""Host-check the *generated* compact target bindings against all original byte hashes.

Usage: python verify_compact_bindings.py <target stage run> <configured host build>
Requires GCC/G++, zlib and OpenSSL development libraries. Real generated LVGL
font/image descriptors and resource-init C++ are compiled; ESP32 allocation and
ROM DEFLATE are replaced by explicit host fixtures. No board measurements.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

SHIMS = {
    "esp_heap_caps.h": '''#pragma once
#include <stdlib.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
extern bool fail_alloc;
inline void* heap_caps_malloc(size_t n,unsigned){return fail_alloc?nullptr:malloc(n);}
inline void heap_caps_free(void*p){free(p);}
''',
    "miniz.h": '''#pragma once
#include <zlib.h>
#include <stdint.h>
#include <stddef.h>
#define TINFL_FLAG_PARSE_ZLIB_HEADER 1
#define TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF 4
#define TINFL_STATUS_DONE 0
struct tinfl_decompressor {int unused;};
inline void tinfl_init(tinfl_decompressor* p){p->unused=0;}
extern bool corrupt_decode;
inline int tinfl_decompress(tinfl_decompressor*,const uint8_t* in,size_t* n,uint8_t*,uint8_t* out,size_t* m,unsigned){unsigned long a=*n,b=*m;int r=uncompress2(out,&b,in,&a);*n=a;*m=b;if(corrupt_decode&&b)out[0]^=1;return r==Z_OK?0:-1;}
''',
    "mbedtls/sha256.h": '''#pragma once
#include <openssl/sha.h>
inline int mbedtls_sha256(const unsigned char* p,size_t n,unsigned char* d,int){return SHA256(p,n,d)?0:-1;}
''',
}


def reference(entry):
    name=entry['name'];group, _, asset=name.partition('.')
    member=entry.get('font_member')
    if member:
        font={'source_han_16':'lv_font_source_han_sans_sc_16_cjk','rio_cjk':'rio_font_cjk'}.get(group,group)
        if member.startswith('kern.'):
            expr=f'static_cast<const lv_font_fmt_txt_kern_classes_t*>(font_desc(&{font})->kern_dsc)->{member[5:]}'
        else:expr=f'font_desc(&{font})->{member}'
        return f'reinterpret_cast<const uint8_t*>({expr})'
    if group.startswith('lv_font_montserrat_'):
        return f'font_data(&{group})'
    if group == 'source_han_16': return 'font_data(&lv_font_source_han_sans_sc_16_cjk)'
    if group == 'rio_cjk': return 'font_data(&rio_font_cjk)'
    if group == 'source_skin': return 'rio_compact_svg_glyph_data()'
    if group == 'home': return 'rio_seed_image_src()->data'
    if group == 'ring': return f'rio_halo::ring_{asset}.packed'
    if group == 'ring_spans': return f'reinterpret_cast<const uint8_t*>(rio_halo::ring_{asset}.spans)'
    if group.startswith(('rio_google_sans_','rio_halo_cjk_','rio_roboto_')): return f'font_data(&{group})'
    if group == 'halo': return f'rio_halo::{asset.removesuffix("_pixels")}.data'
    if group == 'island': return f'rio_island_icons::{asset.removesuffix("_data")}.data'
    if group == 'frost': return f'rio_frost::{asset.removesuffix("_px")}.data'
    if group == 'liquid': return f'rio_liquid::{asset.removesuffix("_px")}.data'
    raise ValueError(f'Unexpected resource: {name}')


def verify(run, host):
    stage=run/'waveshare_146/src'; lv=run/'libraries/lvgl'
    entries=json.loads((run/'compact-visual-evidence.json').read_text())['entries']
    with tempfile.TemporaryDirectory() as temp:
        root=Path(temp); shim=root/'shim'; shim.mkdir()
        for name, text in SHIMS.items():
            p=shim/name;p.parent.mkdir(exist_ok=True);p.write_text(text)
        headers=['lvgl.h','rio_compact_visual.h','rio_svg_native.h','rio_font_cjk.h','rio_halo_ring_data.h','rio_halo_icons.h','rio_island_icons.h','rio_frost_assets.h','rio_liquid_lens.h']
        body=[f'#include "{h}"' for h in headers]+[
            '#include <openssl/sha.h>','#include <cstdio>','#include <cstring>','#include <cstdlib>',
            'bool fail_alloc=false,corrupt_decode=false;',
            'extern "C" const lv_image_dsc_t* rio_seed_image_src(void);',
            'extern "C" const uint8_t* rio_compact_svg_glyph_data();',
            *[f'LV_FONT_DECLARE({e["name"]})' for e in entries if '.' not in e['name'] and e['name'].startswith(('rio_google_sans_','rio_halo_cjk_','rio_roboto_'))],
            'static const lv_font_fmt_txt_dsc_t* font_desc(const lv_font_t* f){return static_cast<const lv_font_fmt_txt_dsc_t*>(f->dsc);}',
            'static const uint8_t* font_data(const lv_font_t* f){return font_desc(f)->glyph_bitmap;}',
            '''static void check(const char* name,const uint8_t* p,size_t n,const char* expected){
                if(!p){fprintf(stderr,"null %s\\n",name);exit(1);}unsigned char d[32];SHA256(p,n,d);char hex[65]{};
                for(int i=0;i<32;i++)snprintf(hex+i*2,3,"%02x",d[i]);
                if(strcmp(hex,expected)){fprintf(stderr,"mismatch %s\\n",name);exit(1);}puts(name);}''',
            'int main(){', 'fail_alloc=true;if(rio_compact_visual_init())return 2;fail_alloc=false;',
            'corrupt_decode=true;if(rio_compact_visual_init())return 3;corrupt_decode=false;',
            'if(!rio_compact_visual_init()||!rio_compact_visual_init())return 4;']
        for e in entries:
            body.append(f'check("{e["name"]}",{reference(e)},{e["bytes"]}u,"{e["sha256"]}");')
        body += ['lv_init();',r'''for(unsigned i=0;i<417u;i++){
            const lv_font_t* f=rio_svg_native::fonts[i];
            auto* d=static_cast<const lv_font_fmt_txt_dsc_t*>(f->dsc);
            if(d->glyph_bitmap!=nullptr)return 5; // immutable descriptors must not bind DRAM
            lv_font_glyph_dsc_t glyph{}; glyph.resolved_font=f; glyph.gid.index=1; glyph.req_raw_bitmap=true;
            const auto* expected=rio_compact_svg_glyph_data()+d->glyph_dsc[1].bitmap_index;
            if(f->get_glyph_bitmap(&glyph,nullptr)!=expected || glyph.resolved_font!=f)return 6;
            const auto& shape=d->glyph_dsc[1];
            if(shape.box_w&&shape.box_h){
                auto* buf=lv_draw_buf_create(shape.box_w,shape.box_h,LV_COLOR_FORMAT_A8,LV_STRIDE_AUTO);
                if(!buf)return 7;
                glyph.req_raw_bitmap=false;glyph.stride=0;
                if(f->get_glyph_bitmap(&glyph,buf)!=buf || glyph.resolved_font!=f)return 8;
                for(unsigned y=0;y<shape.box_h;y++)for(unsigned x=0;x<shape.box_w;x++){
                    unsigned k=y*shape.box_w+x;
                    unsigned nibble=(k%2)?(expected[k/2]&15):(expected[k/2]>>4);
                    if(buf->data[y*buf->header.stride+x]!=nibble*17)return 9;
                }
                lv_draw_buf_destroy(buf);
            }
        }''',
                 'puts("PASS all exact resource hashes, all source fonts raw and expanded pixels verified, OOM/corruption failure before publication, retry and idempotence");return 0;}']
        main=root/'main.cpp';main.write_text('\n'.join(body)+'\n')
        inc=['-I'+str(p) for p in (shim,stage/'app',stage/'assets',lv,lv/'src',host)]+['-DLV_CONF_INCLUDE_SIMPLE','-DLV_LVGL_H_INCLUDE_SIMPLE']
        flags=['-O1','-ffunction-sections','-fdata-sections']+inc
        fonts=[lv/'src/font'/f'{e["name"]}.c' for e in entries if '.' not in e['name'] and e['name'].startswith('lv_font_montserrat_')]
        fonts += [lv/'src/font/lv_font_source_han_sans_sc_16_cjk.c', stage/'assets/rio_font_cjk.c']
        fonts += [stage/'assets'/f'{e["name"]}.c' for e in entries if '.' not in e['name'] and e['name'].startswith(('rio_google_sans_','rio_halo_cjk_','rio_roboto_'))]
        cpp=[stage/'app/rio_compact_visual.cpp',stage/'app/rio_home.cpp',stage/'assets/rio_svg_generated.cpp',main]
        objs=[]
        for src in fonts+cpp:
            obj=root/(src.name+'.o');objs.append(str(obj))
            compiler=['g++','-std=c++17'] if src.suffix=='.cpp' else ['gcc']
            subprocess.run(compiler+flags+['-c',str(src),'-o',str(obj)],check=True)
        exe=root/'verify'
        subprocess.run(['g++','-Wl,--gc-sections',*objs,str(host/'lvgl/lib/liblvgl.a'),'-lz','-lcrypto','-lpthread','-lm','-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('run',type=Path);p.add_argument('host',type=Path);a=p.parse_args();verify(a.run.resolve(),a.host.resolve())

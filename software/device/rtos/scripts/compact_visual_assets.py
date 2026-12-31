"""Losslessly pack immutable UI bitmaps for the ESP32-S3 build.

Only the staged compiler inputs are rewritten. Original fonts/artwork, geometry,
font metrics, rendering behavior and the provisioned SVG image partition remain unchanged. The
board decompresses one checked arena to PSRAM before LVGL is initialized; the
arena is then immutable for the lifetime of all LVGL descriptors.
"""
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib

FONT_SIZES = (14, 16, 18, 20, 24, 28) # active 0.3.0 Montserrat faces
CUSTOM_FONTS = ("rio_google_sans_14", "rio_google_sans_16", "rio_google_sans_18",
                "rio_google_sans_20", "rio_google_sans_42", "rio_google_sans_bold_16",
                "rio_google_sans_bold_26", "rio_roboto_mono_14", "rio_halo_cjk_14", "rio_halo_cjk_26")
MAX_ARENA = 2 * 1024 * 1024


def expect_replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Unexpected generated source: {old[:80]!r}")
    return text.replace(old, new, 1)


class Arena:
    def __init__(self):
        self.raw = bytearray()
        self.entries = []
        self.binders = []

    def put(self, name, data, delta_stride=0, font_member=None):
        self.raw.extend(b'\0' * (-len(self.raw) % 4))
        offset = len(self.raw)
        self.raw.extend(data)
        self.entries.append(dict(name=name, offset=offset, bytes=len(data),
                                 sha256=hashlib.sha256(data).hexdigest()))
        if delta_stride:
            self.entries[-1]["delta_stride"] = delta_stride
        if font_member:
            self.entries[-1]["font_member"] = font_member
        return offset

    def take(self, source, name, key):
        # Generated arrays can contain comments with braces or Unicode escapes.
        # The terminating semicolon is outside their numeric initializers.
        pattern = (r'(?m)^[ \t]*(?:alignas\(4\)\s+)?(?:(?:static|inline|LV_ATTRIBUTE_LARGE_CONST)\s+)*'
                   r'const\s+uint8_t\s+' + re.escape(name) + r'\s*\[\s*\]\s*=\s*\{')
        hits = list(re.finditer(pattern, source))
        if len(hits) != 1:
            raise ValueError(f"Expected one array {key}, got {len(hits)}")
        hit = hits[0]
        end = source.index('};', hit.end())
        vals = re.sub(r'/\*.*?\*/|//[^\n]*', '', source[hit.end():end], flags=re.S)
        data = bytes(int(x.strip(), 0) for x in vals.split(',') if x.strip())
        if not data:
            raise ValueError(f"Empty resource {key}")
        return source[:hit.start()] + source[end+2:], self.put(key, data), len(data)

    def bind(self, name):
        if name in self.binders:
            raise ValueError(f"duplicate binding {name}")
        self.binders.append(name)


def remove_numeric_array(source, typ, name):
    pattern = rf"static const {typ}\s+{name}\s*\[\s*\]\s*=\s*\{{(.*?)\}};"
    matches=list(re.finditer(pattern, source, re.S))
    if len(matches)!=1: raise ValueError(f"Unexpected font array {name}")
    m=matches[0]
    body=re.sub(r'/\*.*?\*/|//[^\n]*', '', m[1], flags=re.S)
    return source[:m.start()]+source[m.end():],body


def glyph_bytes(body):
    # LVGL's pinned small descriptor ABI: 20-bit index, 12-bit advance,
    # then four 8-bit geometry fields. Runtime checks this exact layout.
    fields=('bitmap_index','adv_w','box_w','box_h','ofs_x','ofs_y')
    out=bytearray()
    for item in re.findall(r'\{([^{}]*)\}',body):
        if item.strip()=='0': vals=[0]*6
        else:
            pairs=re.findall(r'\.(\w+)\s*=\s*(-?\d+)',item)
            if tuple(k for k,_ in pairs)!=fields: raise ValueError('Unknown glyph descriptor layout')
            vals=[int(v) for _,v in pairs]
        i,adv,w,h,x,y=vals
        if not (0<=i<1<<20 and 0<=adv<1<<12): raise ValueError('Glyph bitfield overflow')
        out.extend(struct.pack('<IBBbb',i|(adv<<20),w,h,x,y))
    if not out or re.sub(r'\{[^{}]*\}|[,\s]', '', body): raise ValueError('Unexpected glyph table')
    return bytes(out)


def bind_font(arena, path, symbol, array, desc, before_endif=False):
    s, off, _ = arena.take(path.read_text(), array, symbol)
    s = expect_replace(s, 'static const lv_font_fmt_txt_dsc_t '+desc, 'static lv_font_fmt_txt_dsc_t '+desc)
    s, n = re.subn(r'(\.glyph_bitmap\s*=\s*)'+re.escape(array)+r'\b', r'\g<1>NULL', s)
    if n != 1: raise ValueError(f"Unexpected font descriptor {symbol}")
    assigns=[f'{desc}.glyph_bitmap = base + {off}u;']
    glyph_name='glyphs' if symbol=='rio_cjk' else 'glyph_dsc'
    s,body=remove_numeric_array(s,'lv_font_fmt_txt_glyph_dsc_t',glyph_name)
    off=arena.put(symbol+'.metrics',glyph_bytes(body),8,'glyph_dsc')
    s,n=re.subn(r'(\.glyph_dsc\s*=\s*)'+glyph_name+r'\b',r'\g<1>NULL',s)
    if n!=1:raise ValueError('Unexpected glyph reference')
    assigns.append(f'{desc}.glyph_dsc = (const lv_font_fmt_txt_glyph_dsc_t*)(base + {off}u);')
    # Preserve all char maps and kerning table values; only the backing arrays
    # move to PSRAM. The handful of pointer-bearing descriptors become mutable.
    cmap_name='cmap' if symbol=='rio_cjk' else 'cmaps'
    cmap_match=re.search(rf'static const lv_font_fmt_txt_cmap_t {cmap_name}(?:\[\])?\s*=\s*',s)
    if not cmap_match:raise ValueError('Missing cmap')
    cmap_end=s.index(';',cmap_match.end())
    cmap_body=s[cmap_match.end():cmap_end]
    if symbol=='rio_cjk': rows=[cmap_body]
    else: rows=re.findall(r'\{([^{}]*)\}',cmap_body)
    s=expect_replace(s,'static const lv_font_fmt_txt_cmap_t '+cmap_name,'static lv_font_fmt_txt_cmap_t '+cmap_name)
    numeric={'uint8_t':'B','int8_t':'b','uint16_t':'H'}
    arrays=list(re.findall(r'static const (uint8_t|int8_t|uint16_t)\s+(unicodes|unicode_list_\d+|glyph_id_ofs_list_\d+|kern_\w+)\s*\[\s*\]\s*=',s))
    for typ,name in arrays:
        s,body=remove_numeric_array(s,typ,name)
        vals=[int(v.strip(),0) for v in body.split(',') if v.strip()]
        data=struct.pack('<'+numeric[typ]*len(vals),*vals)
        target=None; member=None; key=None
        for index,row in enumerate(rows):
            for field in ('unicode_list','glyph_id_ofs_list'):
                if re.search(r'\.'+field+r'\s*=\s*'+name+r'\b',row):
                    if target is not None:raise ValueError('Duplicate cmap reference')
                    target=f'{cmap_name}.{field}' if symbol=='rio_cjk' else f'{cmap_name}[{index}].{field}'
                    member=f'cmaps[{index}].{field}';key=field
        if name.startswith('kern_'):
            key={'kern_class_values':'class_pair_values','kern_left_class_mapping':'left_class_mapping','kern_right_class_mapping':'right_class_mapping'}[name]
            target='kern_classes.'+key;member='kern.'+key
        if target is None:raise ValueError(f'Unbound font array {name}')
        off=arena.put(symbol+'.'+name,data,struct.calcsize(numeric[typ]),member)
        s,n=re.subn(r'(\.'+key+r'\s*=\s*)'+name+r'\b',r'\g<1>NULL',s)
        if n!=1:raise ValueError('Unexpected metadata pointer')
        assigns.append(f'{target} = (const {typ}*)(base + {off}u);')
    if any(name.startswith('kern_') for _,name in arrays):
        s=expect_replace(s,'static const lv_font_fmt_txt_kern_classes_t kern_classes','static lv_font_fmt_txt_kern_classes_t kern_classes')
    binder='rio_bind_'+symbol
    code=f'\nvoid {binder}(const uint8_t *base) {{ '+ ' '.join(assigns)+' }\n'
    if before_endif:
        i=s.rfind('#endif')
        if i<0:raise ValueError('font include guard missing')
        s=s[:i]+code+s[i:]
    else:s+=code
    path.write_text(s);arena.bind(binder)


def delta_stride(entry):
    name=entry['name']
    if 'delta_stride' in entry:return entry['delta_stride']
    return 872 if name=='home.seed' else 16 if name.startswith('ring_spans.') else 352 if name=='frost.seed_px' else 460 if name=='frost.controls_px' else 1 if name.startswith('liquid.') else 0


def delta_transform(raw, entries, inverse=False):
    data=bytearray(raw)
    for e in entries:
        start,size,step=e['offset'],e['bytes'],delta_stride(e)
        if not step or step>=size:continue
        # Forward encoding goes backward, decoding goes forward; no scratch buffer.
        indices=range(start+step,start+size) if inverse else range(start+size-1,start+step-1,-1)
        for i in indices:data[i]=(data[i]+data[i-step] if inverse else data[i]-data[i-step])&255
    return bytes(data)


def bind_images(arena, path, group, namespace, specs):
    s = path.read_text()
    bindings = []
    for array, desc, w, h, bpp in specs:
        s, offset, size = arena.take(s, array, group+'.'+array)
        if size != w*h*bpp:
            raise ValueError(f'Image dimension mismatch {group}.{array}')
        pattern = (r'(?:static|inline) const lv_image_dsc_t '+re.escape(desc)+r'\s*=\s*'
                   r'(\w+)\('+re.escape(array)+rf',\s*{w},\s*{h}\);')
        s,n = re.subn(pattern, f'inline lv_image_dsc_t {desc}=\\1(nullptr,{w},{h});', s)
        if n != 1: raise ValueError(f'Unexpected image descriptor {desc}')
        bindings.append(f'{desc}.data = base + {offset}u;')
    path.write_text(s)
    return namespace, bindings


def compact(staged_app, staged_assets, lvgl_font, output):
    """Generate one packed arena and explicit binders; return verification data."""
    a = Arena()
    # The exact font sizes identified in the linked baseline. These fonts remain
    # enabled; preserve all glyph bits, metrics, kerning, and fallback chains.
    for size in FONT_SIZES:
        f = f'lv_font_montserrat_{size}'
        bind_font(a, lvgl_font/(f+'.c'), f, 'glyph_bitmap', 'font_dsc', True)
    bind_font(a, lvgl_font/'lv_font_source_han_sans_sc_16_cjk.c',
              'source_han_16', 'glyph_bitmap', 'font_dsc', True)
    bind_font(a, staged_assets/'rio_font_cjk.c', 'rio_cjk', 'bitmap', 'desc')
    for font in CUSTOM_FONTS:
        bind_font(a, staged_assets/(font+'.c'), font, 'glyph_bitmap', 'font_dsc', True)
    # Reference fonts are used by source-native LVGL scenes. Keep all 417
    # font descriptors and glyph metrics; only the shared bitmap storage moves.
    p = staged_assets/'rio_svg_generated.cpp'
    s, offset, _ = a.take(p.read_text(), 'glyph_blob', 'source_skin.glyph_blob')
    # Keep 417 descriptors in flash, rather than moving ~10 KiB into scarce
    # internal DRAM. The wrapper copies only the active descriptor on the UI
    # thread's stack. LVGL's pinned bitmap renderer uses this copy synchronously;
    # its raw return points into the lifetime-stable PSRAM arena, not the stack.
    s,n = re.subn(r'static const lv_font_fmt_txt_dsc_t (fd\d+)=\{glyph_blob,', r'static const lv_font_fmt_txt_dsc_t \1={nullptr,', s)
    if n != 417: raise ValueError('Unexpected SVG font table')
    s,n = re.subn(r'v.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt;', 'v.get_glyph_bitmap=compact_svg_bitmap;',s)
    if n != 417: raise ValueError('Unexpected SVG font callbacks')
    wrapper = r'''
static const uint8_t * compact_svg_blob = nullptr;
static const void * compact_svg_bitmap(lv_font_glyph_dsc_t * glyph, lv_draw_buf_t * buf) {
    if (!compact_svg_blob || !glyph || !glyph->resolved_font) return nullptr;
    const lv_font_t * original = glyph->resolved_font;
    lv_font_fmt_txt_dsc_t desc = *static_cast<const lv_font_fmt_txt_dsc_t *>(original->dsc);
    desc.glyph_bitmap = compact_svg_blob;
    lv_font_t view = *original;
    view.dsc = &desc;
    lv_font_glyph_dsc_t local = *glyph;
    local.resolved_font = &view;
    return lv_font_get_bitmap_fmt_txt(&local, buf);
}
'''
    s=expect_replace(s,'namespace rio_svg_native {\n','namespace rio_svg_native {\n'+wrapper)
    s += f'\nnamespace rio_svg_native {{ extern "C" void rio_bind_svg_glyphs(const uint8_t *base) {{compact_svg_blob=base+{offset}u;}} extern "C" const uint8_t* rio_compact_svg_glyph_data() {{return compact_svg_blob;}} }}\n'
    p.write_text(s); a.bind('rio_bind_svg_glyphs')
    # Home seed is local to this translation unit and shared by chat/onboarding.
    p=staged_app/'rio_home.cpp';s=p.read_text()
    vals=(staged_assets/'rio_seed_pixels.inc').read_text()
    data=bytes(int(x.strip(),0) for x in vals.split(',') if x.strip())
    if len(data)!=218*215*4: raise ValueError('Seed dimension mismatch')
    offset=a.put('home.seed',data)
    s=expect_replace(s,'alignas(4) static const uint8_t seed_pixels[]={\n#include "../assets/rio_seed_pixels.h"\n};','')
    s=expect_replace(s,'d.data_size=sizeof(seed_pixels);d.data=seed_pixels;','d.data_size=W*H*4;d.data=nullptr;')
    s=expect_replace(s,'static const lv_image_dsc_t seed=seed_image();','static lv_image_dsc_t seed=seed_image();')
    s+=f'\nextern "C" void rio_bind_home_seed(const uint8_t* base) {{seed.data=base+{offset}u;}}\n'
    p.write_text(s); a.bind('rio_bind_home_seed')
    # Ring tables are already LZ4 blocks. Preserve their compressed bytes and
    # the per-span geometry; the existing runtime ring decoder is unchanged.
    p=staged_assets/'rio_halo_ring_data.h';s=p.read_text(); ring_bind=[]
    for name in ('approval','offline','speaking_cn','playing','done','reminder','phone','computer','document','code'):
        arr=name+'_pixels'; s,offset,size=a.take(s,arr,'ring.'+name)
        # RingSpan is a little-endian 8-byte trivially copyable ABI. Preserve
        # both integer fields exactly and zero its two padding bytes. Verify
        # the target C++ ABI before interpreting the aligned arena.
        matches=list(re.finditer(rf'static const RingSpan {name}_spans\[\]=\{{(.*?)\}};',s,re.S))
        if len(matches)!=1:raise ValueError(f'Unexpected span table {name}')
        m=matches[0]; pairs=re.findall(r'\{(\d+),(\d+)\}',m[1])
        if not pairs or ','.join('{'+x+','+y+'}' for x,y in pairs)!=m[1]:raise ValueError(f'Unexpected span values {name}')
        spans=b''.join(struct.pack('<IHxx',int(x),int(y)) for x,y in pairs)
        span_offset=a.put('ring_spans.'+name,spans)
        s=s[:m.start()]+s[m.end():]
        pattern=rf'static constexpr RingData ring_{name}=\{{{name}_spans,{len(pairs)},{arr},({size},\d+)\}};'
        s,n=re.subn(pattern,rf'inline RingData ring_{name}={{nullptr,{len(pairs)},nullptr,\1}};',s)
        if n!=1:raise ValueError(f'Unexpected ring {name}')
        ring_bind += [f'rio_halo::ring_{name}.packed=base+{offset}u;',f'rio_halo::ring_{name}.spans=reinterpret_cast<const rio_halo::RingSpan*>(base+{span_offset}u);']
    p.write_text(s)
    groups=[]
    groups.append(bind_images(a,staged_assets/'rio_halo_icons.h','halo','rio_halo',
       [(f'badge_{n}_pixels',f'badge_{n}',48,48,4) for n in ('approval','playing','done','reminder','phone','computer','document','code')]+
       [('badge_offline_pixels','badge_offline',42,42,4)]+[(f'shortcut_{i}_pixels',f'shortcut_{i}',40,40,4) for i in range(4)]))
    groups.append(bind_images(a,staged_assets/'rio_island_icons.h','island','rio_island_icons',[(x+'_data',x,w,w,4) for x,w in [('tasks',56),('mic',72),('apps',56)]]))
    groups.append(bind_images(a,staged_assets/'rio_frost_assets.h','frost','rio_frost',[('seed_px','seed',88,88,4),('controls_px','controls',115,52,4)]))
    groups.append(bind_images(a,staged_assets/'rio_liquid_lens.h','liquid','rio_liquid',[('lens_px','lens',340,310,1),('pill_px','pill',236,48,1)]))
    if not 0 < len(a.raw)<=MAX_ARENA: raise ValueError('Visual arena too large')
    filtered=delta_transform(a.raw,a.entries)
    # Zopfli emits the same RFC1950 DEFLATE format as the existing ROM miniz
    # decoder; no new decoder, flash partition or runtime allocation is needed.
    try: import zopfli.zlib
    except ImportError as exc: raise RuntimeError('Install the pinned target compression dependency: pip install zopfli==0.4.3') from exc
    packed=zopfli.zlib.compress(filtered,numiterations=15)
    if delta_transform(zlib.decompress(packed),a.entries,True)!=a.raw:raise ValueError('Visual roundtrip mismatch')
    digest=hashlib.sha256(a.raw).digest()
    def cbytes(data):
        return '\n'.join(','.join(str(x) for x in data[i:i+24])+',' for i in range(0,len(data),24))
    lines=['#include "rio_compact_visual.h"','#include "esp_heap_caps.h"','#include "miniz.h"','#include "mbedtls/sha256.h"','#include <cstring>','#include <cstddef>','#include <type_traits>']
    for header in ['rio_halo_ring_data.h','rio_halo_icons.h','rio_island_icons.h','rio_frost_assets.h','rio_liquid_lens.h']:
        lines.append(f'#include "../assets/{header}"')
    lines.extend(['static_assert(sizeof(rio_halo::RingSpan)==8 && alignof(rio_halo::RingSpan)==4 && offsetof(rio_halo::RingSpan,count)==4);', 'static_assert(std::is_trivially_copyable<rio_halo::RingSpan>::value && __BYTE_ORDER__==__ORDER_LITTLE_ENDIAN__);'])
    lines.extend(['static_assert(LV_FONT_FMT_TXT_LARGE==0 && sizeof(lv_font_fmt_txt_glyph_dsc_t)==8 && alignof(lv_font_fmt_txt_glyph_dsc_t)==4);',
        'static bool glyph_layout_ok(){const lv_font_fmt_txt_glyph_dsc_t probe={0x12345,0x678,0x9a,0xbc,-2,3};const uint8_t expected[]={0x45,0x23,0x81,0x67,0x9a,0xbc,0xfe,3};return std::memcmp(&probe,expected,8)==0;}',
        'static void undo_delta(uint8_t* p,size_t size,size_t step){for(size_t i=step;i<size;++i)p[i]=uint8_t(p[i]+p[i-step]);}'])
    lines.extend(f'extern "C" void {binder}(const uint8_t*);' for binder in a.binders)
    lines.extend([f'alignas(4) static const uint8_t packed[]={{\n{cbytes(packed)}\n}};',f'static constexpr size_t raw_size={len(a.raw)}u;',f'static const uint8_t expected_sha[]={{\n{cbytes(digest)}\n}};','static uint8_t* arena=nullptr;',
        'extern "C" bool rio_compact_visual_init(void) {', ' if(arena)return true;', ' if(!glyph_layout_ok())return false;',
        ' auto* base=static_cast<uint8_t*>(heap_caps_malloc(raw_size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));',
        ' auto* dec=static_cast<tinfl_decompressor*>(heap_caps_malloc(sizeof(tinfl_decompressor),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));',
        ' if(!base||!dec){heap_caps_free(base);heap_caps_free(dec);return false;}',
        ' tinfl_init(dec);size_t input_size=sizeof(packed),output_size=raw_size;',
        ' auto status=tinfl_decompress(dec,packed,&input_size,base,base,&output_size,TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);',
        ' heap_caps_free(dec);uint8_t digest[32];',
        ' if(status!=TINFL_STATUS_DONE||input_size!=sizeof(packed)||output_size!=raw_size){heap_caps_free(base);return false;}'])
    lines += [f' undo_delta(base+{e["offset"]}u,{e["bytes"]}u,{delta_stride(e)}u);' for e in a.entries if 0<delta_stride(e)<e['bytes']]
    lines.extend([' if(mbedtls_sha256(base,raw_size,digest,0)!=0||std::memcmp(digest,expected_sha,32)){heap_caps_free(base);return false;}',
        ' // Publish ONLY after total length, checksum and SHA-256 validation. Lifetime = firmware boot.',
        ' arena=base;'])
    lines += [f' {binder}(base);' for binder in a.binders]
    lines += [' '+s for s in ring_bind]
    lines += [' '+ns+'::'+s for ns,items in groups for s in items]
    lines += [' return true;','}']
    (staged_app/'rio_compact_visual.cpp').write_text('\n'.join(lines)+'\n')
    # Persist only reproducible checks and offsets, not duplicate raw assets.
    info=dict(raw_bytes=len(a.raw),compressed_bytes=len(packed),raw_sha256=digest.hex(),
              compressed_sha256=hashlib.sha256(packed).hexdigest(),entries=a.entries)
    (output/'compact-visual-evidence.json').write_text(json.dumps(info,indent=2)+'\n')
    return info

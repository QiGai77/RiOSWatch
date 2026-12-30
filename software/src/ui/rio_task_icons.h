#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Task illustrations are semantic symbols, NOT screenshots, file contents or status evidence.
// Fixed integer vector geometry; this header is independent of the renderer for host tests.
enum TiId : uint8_t {
 TI_GENERIC, TI_PCB, TI_SCHEMATIC, TI_CAD, TI_PDF, TI_WORD, TI_SHEET, TI_SLIDES,
 TI_CODE, TI_SEARCH, TI_BROWSER, TI_PC, TI_PHONE, TI_MUSIC, TI_CALENDAR, TI_FILES,
 TI_IMAGE, TI_MESSAGE, TI_COUNT
};
enum TiShape : uint8_t { TI_RECT, TI_LINE, TI_DOT };
enum TiTone : uint8_t { TI_PANEL, TI_BODY, TI_ACCENT, TI_PALE, TI_INK, TI_HIGHLIGHT };
struct TiGlyph { TiShape shape; int8_t x,y,u,v,r; TiTone tone; };
struct TiSpec { const char *label; uint32_t color[6]; const TiGlyph *glyphs; uint8_t count; };
static constexpr int TI_MAX_GLYPHS=36;
// x, y: center for rect/dot, starting point for line. For line u,v = end point.
// All glyphs fit a 68 x 68 nominal coordinate system, with rounded, readable shapes.
#define TIR(x,y,w,h,r,t) {TI_RECT,x,y,w,h,r,t}
#define TIL(x,y,x2,y2,r,t) {TI_LINE,x,y,x2,y2,r,t}
#define TIC(x,y,r,t) {TI_DOT,x,y,0,0,r,t}

static constexpr TiGlyph ti_generic[]={
 TIR(0,0,57,49,12,TI_BODY), TIR(0,-7,39,8,4,TI_PALE),
 TIR(-7,7,25,5,2,TI_ACCENT), TIR(-10,17,19,5,2,TI_ACCENT),
 TIC(18,11,8,TI_INK), TIL(15,11,18,14,1,TI_HIGHLIGHT), TIL(18,14,23,7,1,TI_HIGHLIGHT)
};
static constexpr TiGlyph ti_pcb[]={
 TIR(0,0,62,50,6,TI_BODY), TIR(0,0,56,44,4,TI_ACCENT), TIR(0,0,52,40,4,TI_BODY),
 TIC(-25,-19,3,TI_HIGHLIGHT),TIC(-25,-19,1,TI_INK),TIC(25,-19,3,TI_HIGHLIGHT),TIC(25,-19,1,TI_INK),
 TIC(-25,19,3,TI_HIGHLIGHT),TIC(-25,19,1,TI_INK),TIC(25,19,3,TI_HIGHLIGHT),TIC(25,19,1,TI_INK),
 // copper traces, microcontroller legs, and SMD connector
 TIL(-20,-10,-12,-10,1,TI_PALE),TIL(-12,-10,-7,-5,1,TI_PALE),
 TIL(-20,9,-12,9,1,TI_PALE),TIL(-12,9,-7,5,1,TI_PALE),
 TIL(7,-6,13,-12,1,TI_PALE),TIL(13,-12,22,-12,1,TI_PALE),
 TIL(7,6,13,12,1,TI_PALE),TIL(13,12,22,12,1,TI_PALE),
 TIR(-10,-5,7,2,1,TI_HIGHLIGHT),TIR(-10,0,7,2,1,TI_HIGHLIGHT),TIR(-10,5,7,2,1,TI_HIGHLIGHT),
 TIR(10,-5,7,2,1,TI_HIGHLIGHT),TIR(10,0,7,2,1,TI_HIGHLIGHT),TIR(10,5,7,2,1,TI_HIGHLIGHT),
 TIR(0,0,17,20,3,TI_INK),TIC(-4,-6,2,TI_PALE),TIR(1,5,8,2,1,TI_ACCENT),
 TIR(-17,-3,6,7,1,TI_INK),TIR(-19,3,9,3,1,TI_HIGHLIGHT),
 TIR(22,0,8,15,2,TI_INK),TIR(22,-4,5,2,1,TI_HIGHLIGHT),TIR(22,0,5,2,1,TI_HIGHLIGHT),TIR(22,4,5,2,1,TI_HIGHLIGHT),
 TIR(1,18,14,3,1,TI_PALE)
};
static constexpr TiGlyph ti_schematic[]={
 TIR(0,0,60,48,8,TI_BODY),TIR(0,0,52,40,5,TI_PALE),
 TIL(-20,-12,-20,11,1,TI_INK),TIL(-20,-12,-7,-12,1,TI_INK),
 TIR(0,-12,14,7,2,TI_BODY),TIR(0,-12,10,3,1,TI_HIGHLIGHT),
 TIL(7,-12,20,-12,1,TI_INK),TIL(20,-12,20,11,1,TI_INK),TIL(-20,11,-3,11,1,TI_INK),
 TIL(3,11,20,11,1,TI_INK),TIL(-3,4,-3,18,1,TI_INK),TIL(3,4,3,18,1,TI_INK),
 TIL(-20,0,-7,0,1,TI_INK),TIL(7,0,20,0,1,TI_INK),TIR(0,0,14,7,2,TI_ACCENT),
 TIC(-20,0,3,TI_INK),TIC(20,0,3,TI_INK),TIC(-20,-12,2,TI_INK),TIC(20,-12,2,TI_INK)
};
static constexpr TiGlyph ti_cad[]={
 // Isometric line drawing in a drafting tile.
 TIR(0,0,58,53,8,TI_BODY),
 TIL(-25,16,25,16,1,TI_ACCENT),TIL(-25,-16,-25,20,1,TI_ACCENT),TIL(25,-16,25,20,1,TI_ACCENT),
 TIL(0,-25,24,-12,2,TI_PALE),TIL(24,-12,24,13,2,TI_PALE),
 TIL(24,13,0,26,2,TI_PALE),TIL(0,26,-24,13,2,TI_PALE),TIL(-24,13,-24,-12,2,TI_PALE),TIL(-24,-12,0,-25,2,TI_PALE),
 TIL(-24,-12,0,1,2,TI_HIGHLIGHT),TIL(0,1,24,-12,2,TI_HIGHLIGHT),TIL(0,1,0,26,2,TI_HIGHLIGHT),
 TIL(0,-25,0,-13,1,TI_ACCENT),TIL(-13,-5,0,-12,1,TI_ACCENT),TIL(0,-12,13,-5,1,TI_ACCENT),
 TIC(0,1,3,TI_HIGHLIGHT)
};
static constexpr TiGlyph ti_pdf[]={
 TIR(0,0,45,57,6,TI_PALE), TIR(13,-19,14,13,3,TI_ACCENT),
 TIR(-7,-12,21,3,1,TI_BODY),TIR(-5,-5,25,3,1,TI_BODY),
 TIR(0,12,53,23,5,TI_ACCENT),
 // PDF monogram, rendered as strokes rather than a Latin font dependency.
 TIL(-19,6,-19,18,1,TI_INK),TIL(-19,6,-14,6,1,TI_INK),TIL(-14,6,-12,9,1,TI_INK),TIL(-12,9,-14,12,1,TI_INK),TIL(-14,12,-19,12,1,TI_INK),
 TIL(-5,6,-5,18,1,TI_INK),TIL(-5,6,0,6,1,TI_INK),TIL(0,6,3,9,1,TI_INK),TIL(3,9,3,15,1,TI_INK),TIL(3,15,0,18,1,TI_INK),TIL(0,18,-5,18,1,TI_INK),
 TIL(11,6,11,18,1,TI_INK),TIL(11,6,19,6,1,TI_INK),TIL(11,12,17,12,1,TI_INK)
};
static constexpr TiGlyph ti_word[]={
 TIR(7,0,40,56,6,TI_PALE),TIR(19,-19,14,13,3,TI_ACCENT),
 TIR(13,-11,14,3,1,TI_BODY),TIR(13,-3,14,3,1,TI_BODY),TIR(13,5,14,3,1,TI_BODY),TIR(13,13,14,3,1,TI_BODY),TIR(13,21,14,3,1,TI_BODY),
 TIR(-12,1,34,35,6,TI_BODY),
 TIL(-24,-7,-19,10,2,TI_PALE),TIL(-19,10,-12,-2,2,TI_PALE),TIL(-12,-2,-5,10,2,TI_PALE),TIL(-5,10,0,-7,2,TI_PALE)
};
static constexpr TiGlyph ti_sheet[]={
 TIR(5,0,44,57,6,TI_PALE),TIR(18,-19,14,13,3,TI_ACCENT),TIR(8,-10,32,7,2,TI_BODY),
 TIL(-8,-3,24,-3,1,TI_BODY),TIL(-8,5,24,5,1,TI_BODY),TIL(-8,13,24,13,1,TI_BODY),TIL(-8,21,24,21,1,TI_BODY),
 TIL(1,-6,1,22,1,TI_BODY),TIL(12,-6,12,22,1,TI_BODY),TIL(23,-6,23,22,1,TI_BODY),
 TIR(-13,4,30,33,6,TI_BODY),TIL(-22,-5,-4,13,2,TI_PALE),TIL(-4,-5,-22,13,2,TI_PALE)
};
static constexpr TiGlyph ti_slides[]={
 TIR(0,-2,58,43,6,TI_PALE),TIR(0,-2,50,35,4,TI_BODY),TIR(0,-16,42,5,2,TI_ACCENT),
 TIR(-13,4,7,14,2,TI_HIGHLIGHT),TIR(-2,0,7,22,2,TI_ACCENT),TIR(9,-3,7,28,2,TI_PALE),
 TIR(0,21,18,3,1,TI_PALE),TIL(0,18,0,23,2,TI_PALE),TIL(-8,27,0,23,1,TI_PALE),TIL(0,23,8,27,1,TI_PALE)
};
static constexpr TiGlyph ti_code[]={
 TIR(0,0,60,47,8,TI_BODY),TIR(0,2,52,35,5,TI_INK),
 TIC(-19,-17,2,TI_ACCENT),TIC(-12,-17,2,TI_PALE),TIC(-5,-17,2,TI_HIGHLIGHT),
 TIL(-8,-8,-19,2,2,TI_PALE),TIL(-19,2,-8,13,2,TI_PALE),
 TIL(8,-8,19,2,2,TI_ACCENT),TIL(19,2,8,13,2,TI_ACCENT),TIL(5,-11,-5,16,1,TI_HIGHLIGHT)
};
static constexpr TiGlyph ti_search[]={
 TIR(-4,-3,45,50,8,TI_BODY),TIR(-5,-14,25,4,2,TI_PALE),TIR(-8,-5,19,3,1,TI_PALE),
 TIR(-10,4,16,3,1,TI_PALE),TIR(-12,13,12,3,1,TI_PALE),
 TIC(10,3,15,TI_ACCENT),TIC(10,3,10,TI_INK),TIC(8,0,5,TI_BODY),
 TIL(21,15,29,26,4,TI_ACCENT),TIC(29,26,3,TI_PALE)
};
static constexpr TiGlyph ti_browser[]={
 TIR(0,0,60,47,9,TI_BODY),TIR(0,6,52,33,5,TI_PALE),
 TIR(5,-15,30,7,3,TI_INK),TIC(-20,-15,2,TI_PALE),TIC(-13,-15,2,TI_HIGHLIGHT),
 TIC(0,5,13,TI_ACCENT),TIC(0,5,10,TI_BODY),TIL(-10,5,10,5,1,TI_PALE),
 TIL(0,-5,0,15,1,TI_PALE),TIL(-6,-3,-8,5,1,TI_PALE),TIL(-8,5,-6,13,1,TI_PALE),TIL(6,-3,8,5,1,TI_PALE),TIL(8,5,6,13,1,TI_PALE)
};
static constexpr TiGlyph ti_pc[]={
 TIR(0,-5,61,44,7,TI_ACCENT),TIR(0,-5,53,36,4,TI_INK),
 TIR(-13,-16,20,4,2,TI_PALE),TIR(-16,-8,14,3,1,TI_BODY),
 TIR(-13,0,20,3,1,TI_BODY),TIR(-17,7,12,3,1,TI_BODY),
 TIL(5,-3,5,10,1,TI_HIGHLIGHT),TIL(5,-3,15,6,1,TI_HIGHLIGHT),TIL(15,6,10,7,1,TI_HIGHLIGHT),TIL(10,7,13,12,1,TI_HIGHLIGHT),
 TIR(0,18,12,8,2,TI_ACCENT),TIR(0,26,36,5,2,TI_PALE)
};
static constexpr TiGlyph ti_phone[]={
 TIR(0,0,34,60,9,TI_ACCENT),TIR(0,0,28,54,6,TI_INK),
 TIR(0,-23,10,3,1,TI_BODY),TIC(0,-10,8,TI_PALE),
 TIR(0,5,18,4,2,TI_ACCENT),TIR(0,13,14,3,1,TI_BODY),TIR(0,24,10,2,1,TI_PALE)
};
static constexpr TiGlyph ti_music[]={
 TIR(0,0,56,55,14,TI_BODY),TIC(0,0,22,TI_INK),
 TIC(0,0,17,TI_ACCENT),TIC(0,0,13,TI_BODY),TIC(0,0,8,TI_INK),
 TIC(0,0,5,TI_HIGHLIGHT),TIC(0,0,2,TI_PALE),
 TIL(10,-17,23,-26,2,TI_PALE),TIL(23,-26,26,-9,2,TI_PALE),TIC(26,-7,4,TI_HIGHLIGHT)
};
static constexpr TiGlyph ti_calendar[]={
 TIR(0,3,56,50,8,TI_PALE),TIR(0,-16,56,13,5,TI_ACCENT),
 TIR(-13,-22,5,13,2,TI_INK),TIR(13,-22,5,13,2,TI_INK),
 TIR(-15,-3,7,5,2,TI_BODY),TIR(0,-3,7,5,2,TI_BODY),TIR(15,-3,7,5,2,TI_BODY),
 TIR(-15,8,7,5,2,TI_BODY),TIC(0,8,7,TI_HIGHLIGHT),TIR(15,8,7,5,2,TI_BODY),
 TIR(-15,19,7,5,2,TI_BODY),TIR(0,19,7,5,2,TI_BODY),TIR(15,19,7,5,2,TI_BODY),
 TIC(0,8,2,TI_INK)
};
static constexpr TiGlyph ti_files[]={
 TIR(-12,-17,27,15,5,TI_BODY),TIR(0,-6,61,35,7,TI_BODY),
 TIR(13,-4,24,38,4,TI_PALE),TIR(13,-10,12,3,1,TI_ACCENT),
 TIR(0,10,61,30,7,TI_ACCENT),TIR(0,2,45,3,1,TI_PALE),TIR(-12,13,21,4,2,TI_INK)
};
static constexpr TiGlyph ti_image[]={
 TIR(0,0,59,49,7,TI_PALE),TIR(0,0,50,40,4,TI_BODY),TIC(12,-10,6,TI_HIGHLIGHT),
 TIL(-23,14,-8,-4,2,TI_ACCENT),TIL(-8,-4,5,12,2,TI_ACCENT),TIL(0,8,11,-1,2,TI_PALE),
 TIL(11,-1,23,14,2,TI_PALE),TIR(0,16,43,4,2,TI_ACCENT)
};
static constexpr TiGlyph ti_message[]={
 TIR(0,0,59,42,7,TI_PALE),TIR(0,0,53,36,5,TI_BODY),
 TIL(-25,-15,0,6,2,TI_PALE),TIL(0,6,25,-15,2,TI_PALE),
 TIL(-25,15,-10,1,1,TI_ACCENT),TIL(25,15,10,1,1,TI_ACCENT),
 TIC(23,-18,9,TI_ACCENT),TIC(23,-18,3,TI_HIGHLIGHT)
};
#undef TIR
#undef TIL
#undef TIC

template<size_t N> constexpr TiSpec ti_spec(const char *label,uint32_t panel,uint32_t body,uint32_t accent,
 uint32_t pale,uint32_t ink,uint32_t highlight,const TiGlyph (&glyphs)[N]){
 static_assert(N<=TI_MAX_GLYPHS,"Task glyph table is larger than item pool");
 return {label,{panel,body,accent,pale,ink,highlight},glyphs,(uint8_t)N};
}
static constexpr TiSpec ti_library[]={
 ti_spec("Task",         0x293448,0x526784,0xA8C7FA,0xE1ECFD,0x162943,0xFFFFFF,ti_generic),
 ti_spec("PCB design",   0x223D32,0x347454,0x91D8A8,0xD5F0DA,0x132B22,0xEEDB91,ti_pcb),
 ti_spec("Schematic",    0x263C41,0x52777D,0x8CD8D7,0xD9F0EE,0x1B383E,0xF4DC9E,ti_schematic),
 ti_spec("CAD model",    0x27374D,0x3C5574,0x6D9ED3,0xD3E8FA,0x17273A,0x9ACDFF,ti_cad),
 ti_spec("PDF document", 0x4A3134,0xA56462,0xF3A4A1,0xFBE8E5,0x633539,0xFFEBD5,ti_pdf),
 ti_spec("Document",     0x29394E,0x4F75AB,0xA7C8F9,0xE2EBFB,0x1E3555,0xFFFFFF,ti_word),
 ti_spec("Spreadsheet",  0x263D34,0x387858,0x98E0B3,0xDAF2E3,0x1B3727,0xFFFFFF,ti_sheet),
 ti_spec("Presentation", 0x49382D,0xA47144,0xF1BF83,0xFBEACF,0x563D25,0xFFDA9A,ti_slides),
 ti_spec("Code",         0x353146,0x75669B,0xC5ABF6,0xEBE2FF,0x242139,0x9CE2C2,ti_code),
 ti_spec("Research",     0x27384A,0x5F86B5,0xA8C7FA,0xE1ECFA,0x1D3855,0xFFFFFF,ti_search),
 ti_spec("Web browser",  0x233D40,0x527C80,0x90D8D4,0xDDF1ED,0x1B383C,0xF8D59B,ti_browser),
 ti_spec("Computer",     0x29394F,0x5377A8,0xA8C7FA,0xDAE8FD,0x182B45,0xF5D99C,ti_pc),
 ti_spec("Mobile",       0x223C44,0x476F7C,0x8CDCEA,0xDAF4FA,0x172D36,0xFFFFFF,ti_phone),
 ti_spec("Music",        0x3A3048,0x756091,0xD5B7F9,0xF0E6FF,0x251E32,0xF7C5D9,ti_music),
 ti_spec("Calendar",     0x463B2B,0x9C8553,0xE5C47C,0xFBEDCD,0x5B4A2E,0xF8CE75,ti_calendar),
 ti_spec("Files",        0x3B3B2C,0x9B9059,0xE4CF83,0xFAEEC5,0x574D2C,0xFFFFFF,ti_files),
 ti_spec("Image",        0x334235,0x527459,0xA2D5A3,0xE4F4DE,0x243D28,0xF9D78A,ti_image),
 ti_spec("Message",      0x2E3A4D,0x607C9E,0xADC6E8,0xE5EFFB,0x21334B,0xFFFFFF,ti_message)
};
static_assert(sizeof(ti_library)/sizeof(ti_library[0])==TI_COUNT,"Every task type needs an illustration");

#pragma once
#include "lvgl.h"
#include <initializer_list>
#include "../assets/rio_font_cjk.h"
LV_FONT_DECLARE(rio_google_sans_14)
LV_FONT_DECLARE(rio_google_sans_16)
LV_FONT_DECLARE(rio_google_sans_18)
LV_FONT_DECLARE(rio_google_sans_20)
LV_FONT_DECLARE(rio_google_sans_bold_16)
LV_FONT_DECLARE(rio_google_sans_bold_26)
LV_FONT_DECLARE(rio_google_sans_42)
LV_FONT_DECLARE(rio_roboto_mono_14)
// Latin uses Google Sans (small-text optical size for body) / Roboto Mono for code. Noto Sans SC resolves
// CJK; the final LVGL fallback exists only for the system's PUA icon glyphs.
namespace rio_ui_fonts {
inline const lv_font_t* text(unsigned size,bool bold=false){
 static lv_font_t cjk=rio_font_cjk, r14=rio_google_sans_14,r16=rio_google_sans_16,r18=rio_google_sans_18,r20=rio_google_sans_20,b16=rio_google_sans_bold_16,b26=rio_google_sans_bold_26,r42=rio_google_sans_42;
 cjk.fallback=&lv_font_montserrat_16;
 for(auto*f:{&r14,&r16,&r18,&r20,&b16,&b26,&r42})f->fallback=&cjk;
 if(size>=36)return &r42;if(size>=24)return &b26;if(bold)return &b16;if(size>=20)return &r20;if(size>=18)return &r18;if(size>=16)return &r16;return &r14;
}
inline const lv_font_t* mono(){static lv_font_t m=rio_roboto_mono_14;m.fallback=&rio_font_cjk;return &m;}
inline const lv_font_t* legacy_size(const lv_font_t*f){
 if(!f)return text(16);
 if(f==&lv_font_montserrat_12||f==&lv_font_montserrat_14)return text(14);
 if(f==&lv_font_montserrat_16)return text(16);
 if(f==&lv_font_montserrat_18)return text(18);
 if(f==&lv_font_montserrat_20||f==&lv_font_montserrat_22)return text(20);
 if(f==&lv_font_montserrat_24||f==&lv_font_montserrat_28||f==&lv_font_montserrat_32)return text(26,true);
 if(f==&lv_font_montserrat_40||f==&lv_font_montserrat_48)return text(42);
 return f;
}
}

# Seed mascot asset

`rio_seed.png` reproduces the user-selected original R05/R07 Seed body already in `E:/Oriole-Agent-R11/Oriole/assets/agent/pearl.png` (original ImageGen asset, no third-party characters). `rio_seed_pose.h` preserves its original project pose equations. `generate_seed.py` converts the body PNG into native LVGL ARGB8888 pixels reproducibly (Pillow). No extra runtime image decoder, network service, audio or new design is required.

The native LVGL home animates the original 218×215 pearl body, expressive vector eyes and breathing segmented glow. Asset data is 187,480 bytes plus an image descriptor. The same body texture covers every state; no frame atlas allocation. For host preview, compile rio_home.cpp as part of RiOS-Watch's desktop simulator and cycle model states. The model owns all task/speech/music data; this view never performs a remote action.

When LV_FONT_SOURCE_HAN_SANS_SC_16_CJK=1, status/caption/transcript preserve the original Latin Montserrat typography and use RiOS CJK, a 16 px 2bpp derivative of the existing R11 OFL NotoSansSC bitmap subset. Its 3,785 non-ASCII glyphs use 221,023 bitmap bytes (~259 KB with descriptors) and chain to the LVGL built-in 1,338-character Source Han fallback. See NotoSansSC-OFL.txt and generate_cjk.py. Coverage is broad but not complete Unicode; unsupported characters use LVGL placeholders.


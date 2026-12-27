from PIL import Image
from pathlib import Path
p = Path(__file__).resolve().parent
im = Image.open(p/'rio_seed.png').convert('RGBA')
assert im.size == (218,215)
b = bytes(v for r,g,b,a in im.getdata() for v in (b,g,r,a))
(p/'rio_seed_pixels.inc').write_text('\n'.join(','.join(f'0x{x:02x}' for x in b[i:i+20])+',' for i in range(0,len(b),20))+'\n')

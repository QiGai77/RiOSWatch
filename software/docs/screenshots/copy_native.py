from PIL import Image
from pathlib import Path
import hashlib
paths={
'home':'home-preview/home-idle.png','code':'home-preview/state-5.png','music':'home-preview/state-10.png',
'tasks':'tasks-native/tasks-list.png','task-detail':'tasks-native/tasks-detail.png','task-complete':'tasks-native/tasks-complete.png',
'chinese':'home-preview/home-cjk.png','applications':'app-smoke/gallery.png','timer':'app-smoke/timer.png'}
d=Path('docs');target=d/'screenshots';target.mkdir(exist_ok=True)
for name,source in paths.items():
 im=Image.open(d/source)
 assert im.size==(466,466), source
 out=target/(name+'.png')
 im.save(out,format='PNG',optimize=True)
 reloaded=Image.open(out)
 assert im.convert('RGBA').tobytes()==reloaded.convert('RGBA').tobytes()
 print(f'{out}: {out.stat().st_size:,} bytes, pixels identical')

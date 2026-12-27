import {readdir,readFile,writeFile,mkdir} from 'node:fs/promises';
import {extname} from 'node:path';
import {fileURLToPath} from 'node:url';
const publicDir=fileURLToPath(new URL('./public/',import.meta.url));
const dist=fileURLToPath(new URL('./dist/server/',import.meta.url));
await mkdir(dist,{recursive:true});
const files=await readdir(publicDir,{withFileTypes:true});
const mime={'.html':'text/html; charset=utf-8','.css':'text/css; charset=utf-8','.js':'text/javascript; charset=utf-8','.png':'image/png','.svg':'image/svg+xml','.json':'application/json; charset=utf-8','.webp':'image/webp','.woff2':'font/woff2','.ttf':'font/ttf'};
const assets={};
for(const f of files){
  if(!f.isFile())continue;
  const ext=extname(f.name);
  if(!mime[ext])continue;
  const b=await readFile(publicDir+f.name);
  const binary=['.png','.webp','.woff2','.ttf'].includes(ext);
  assets['/'+f.name]={type:mime[ext],body:binary?b.toString('base64'):b.toString('utf8'),encoding:binary?'base64':'utf8',binary};
}
if(!assets['/index.html'])throw Error('No index.html');
await writeFile(dist+'assets.js','const assets = '+JSON.stringify(assets)+';\nexport {assets}; export default assets;\n');
console.log('Built '+Object.keys(assets).length+' assets');

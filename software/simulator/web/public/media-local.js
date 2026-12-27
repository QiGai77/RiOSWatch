/* Owner-selected local metadata/lyrics. No network or storage. */
(()=>{'use strict';
const clean=(v,n=120)=>String(v??'').replace(/[\u0000-\u001f\u007f]/g,' ').trim().slice(0,n);
function lyrics(text){if(typeof text!=='string'||text.length>65536)throw Error('Lyrics too large');const timed=[],plain=[];for(const raw of text.split(/\r?\n/).slice(0,2000)){const line=raw.trim();if(!line||/^\[(ti|ar|al|by|offset):/i.test(line))continue;const m=[...line.matchAll(/\[(\d{1,3}):([0-5]\d)(?:\.(\d{1,3}))?\]/g)],body=clean(line.replace(/\[(\d{1,3}):([0-5]\d)(?:\.(\d{1,3}))?\]/g,''),240);if(!body)continue;if(m.length)for(const a of m)timed.push({at:Number(a[1])*60+Number(a[2])+Number('0.'+(a[3]||'0')),text:body});else plain.push(body)}return{timed:timed.sort((a,b)=>a.at-b.at).slice(0,2000),plain:plain.slice(0,2000)}}
function lineAt(l,sec){if(!l||!Number.isFinite(sec))return'';let a=l.timed||[],lo=0,hi=a.length;while(lo<hi){const mid=(lo+hi)>>1;if(a[mid].at<=sec)lo=mid+1;else hi=mid}return lo?a[lo-1].text:''}
function metadata(v,name){return{title:clean(v.title)||clean(name),artist:clean(v.artist),album:clean(v.album)}}
function nextIndex(tracks,selection,group,delta,repeat){let ids=tracks.map((t,i)=>[t,i]).filter(([t])=>!group||t.group===group).map(([,i])=>i);if(!ids.length)return -1;let i=ids.indexOf(selection);if(i<0)return ids[0];i+=delta;if(i<0||i>=ids.length)return repeat?ids[(i+ids.length)%ids.length]:-1;return ids[i]}
window.RioMediaLocal={lyrics,lineAt,metadata,nextIndex};
})();
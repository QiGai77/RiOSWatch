/* Owner-local read-only reports; no public network or device commands. */
(()=>{'use strict';
function header(R,name){return '<div class="rio-app-clock">'+R.esc(R.clock().time)+'</div><div class="rio-app-demo">OWNER STATUS</div><div class="rio-app-head">'+R.esc(name)+'</div><button class="rio-app-back" data-go="applications" aria-label="Back">'+R.icon('chevron-left',26)+'</button>'}
function card(R,title,detail){return '<div class="rio-app-card"><strong>'+R.esc(title)+'</strong><p>'+R.esc(detail)+'</p></div>'}
function render(R,page){const report=window.RioLocal?.dailyStatus?.(),d=report?.daily||{};let title,body='';
 if(page==='app:phone-media'){title='Phone media';const phone=d.phone,media=phone?.media;body=phone?.connected&&media?card(R,media.state||'Unknown',media.app||'Paired phone')+card(R,'Controls',media.control?'Use the owner-authorized phone control page.':'Phone media control unavailable.'):card(R,'Unavailable','No current authorized phone media report.');body+='<button class="rio-app-button primary" data-action="app-pair">Open phone controls</button>'}
 else if(page==='app:host-notifications'){title='Host notices';const n=d.notifications;body=Array.isArray(n)?(n.length?n.map(v=>card(R,v.app||'Notification',v.title||'Selected notice')).join(''):card(R,'No shared notices','No authorized notifications reported.')):card(R,'Unavailable','No owner-selected notifications.');}
 else if(page==='app:workouts'){title='Workout';body=card(R,'Unavailable','No verified workout feed or hardware sensor readings.');}
 else if(page==='app:mini-apps'){title='Mini apps';body=card(R,'Unavailable','No approved mini-app runtime reports.');}
 else if(page==='app:wallet'){title='Wallet';body=card(R,'Unavailable','No authorized payment provider. No cards, balances or payment results displayed.');}
 else return null;
 return header(R,title)+'<div class="rio-app-scroll"><div class="rio-app-list">'+body+(report?card(R,'Report time',new Date(report.fetched_at).toLocaleTimeString()):card(R,'Read-only','Connect owner-local viewer for reported state.'))+'<button class="rio-app-button" data-action="local-open">Local connection</button>'+(report?'<button class="rio-app-button" data-action="host-refresh">Refresh status</button>':'')+'</div></div>';
}
window.RioHostDaily={render};
})();
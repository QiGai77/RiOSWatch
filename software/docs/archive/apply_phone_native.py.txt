#!/usr/bin/env python3
"""Apply only RiOS Phone23 native changes in an isolated copy of V2/c7061c4.
Shared files may also contain V3 work; check strict anchors and do not blindly overwrite.
"""
from pathlib import Path
import sys
root=Path(sys.argv[1])
def edit(path,changes):
    p=root/path;s=p.read_text()
    for old,new in changes:
        if s.count(old)!=1:raise RuntimeError(path+": missing/ambiguous anchor "+repr(old[:80]))
        s=s.replace(old,new,1)
    p.write_text(s)
edit("include/rio_ui.h",[
 ('#include "rio_daily.h"','#include "rio_daily.h"\n#include "rio_phone.h"'),
 ('RIO_ACT_DOCUMENT_REQUEST=100} RioAction;','RIO_ACT_DOCUMENT_REQUEST=100,RIO_ACT_PHONE_ANSWER=111,RIO_ACT_PHONE_HANGUP=112} RioAction;'),
 ('RIO_APP_FILES=19} RioApp;','RIO_APP_FILES=19,RIO_APP_PHONE=23} RioApp;'),
 ('} RioWatchServices;',' RioPhoneStatus phone;\n} RioWatchServices;')
])
edit("src/rio_app.cpp",[
 ('RIO_APP_HEALTH,RIO_APP_FILES};','RIO_APP_HEALTH,RIO_APP_FILES,RIO_APP_PHONE};'),
 ('if(e.value<=RIO_APP_FILES){','if(e.value<=RIO_APP_FILES||e.value==RIO_APP_PHONE){'),
 (' case RIO_ACT_NOTIFICATION_READ:',' case RIO_ACT_PHONE_ANSWER:case RIO_ACT_PHONE_HANGUP:\n   if(m.online&&!m.demo&&m.page==RIO_APP_DETAIL&&m.app==RIO_APP_PHONE&&e.value==m.watch_services_seq&&\n      (e.action==RIO_ACT_PHONE_ANSWER?rio_phone_can_answer(&m.watch_services.phone):rio_phone_can_hangup(&m.watch_services.phone)))request(e.action,e.value);\n   break;\n case RIO_ACT_NOTIFICATION_READ:'),
 (' const auto& s=*p;\n if(!svc_status(s.weather.status)',' const auto& s=*p;\n if(!rio_phone_status_valid(&s.phone))return false;\n if(!svc_status(s.weather.status)'),
 ('m.app_focus<=RIO_APP_FILES)rio_app_dispatch','(m.app_focus<=RIO_APP_FILES||m.app_focus==RIO_APP_PHONE))rio_app_dispatch')
])
edit("src/rio_apps.cpp",[
 ('{RIO_APP_FILES,"Files","resource explorer",LV_SYMBOL_DIRECTORY,TEAL}','{RIO_APP_FILES,"Files","resource explorer",LV_SYMBOL_DIRECTORY,TEAL},\n {RIO_APP_PHONE,"Phone","paired call controls",LV_SYMBOL_CALL,GREEN}'),
 ('    case RIO_APP_CAMERA:show_pair','    case RIO_APP_PHONE:\n        a->primary=label(a->main,"Not linked",62,127,342,32,BLUE);\n        a->detail=label(a->main,"Connect in RiOS phone app",68,188,330,20,MUTED);\n        a->service_bindings[0]=a->used;a->service_controls[0]=button(a,a->main,"Answer",91,248,132,60,RIO_ACT_PHONE_ANSWER,0,true).o;\n        a->service_bindings[1]=a->used;a->service_controls[1]=button(a,a->main,"Hang up",242,248,132,60,RIO_ACT_PHONE_HANGUP).o;\n        a->service_status=label(a->main,"Local phone approval required",60,338,346,16,MUTED);break;\n    case RIO_APP_CAMERA:show_pair'),
 ('    case RIO_APP_CALCULATOR:\n        if(a->primary)','    case RIO_APP_PHONE:{\n        const auto& p=m->watch_services.phone;const char* states[]={"Unavailable","No ongoing call","Incoming call","In call","On hold","Dialing"};\n        text(a->primary,m->online&&!m->demo&&p.connected&&p.state<=RIO_CALL_DIALING?states[p.state]:"Not linked");\n        text(a->detail,p.pending?"Confirm on phone":p.connected?(p.control?"Review the actual call":"Status only"):"Open RiOS companion");\n        control_enabled(a->service_controls[0],m->online&&!m->demo&&rio_phone_can_answer(&p));\n        control_enabled(a->service_controls[1],m->online&&!m->demo&&rio_phone_can_hangup(&p));\n        a->binding[a->service_bindings[0]].value=m->watch_services_seq;a->binding[a->service_bindings[1]].value=m->watch_services_seq;\n        break;}\n    case RIO_APP_CALCULATOR:\n        if(a->primary)')
])
edit("src/platform_host.cpp",[
 ('m->app==RIO_APP_FILES?"FILES":apps[m->app]','m->app==RIO_APP_PHONE?"PHONE":m->app==RIO_APP_FILES?"FILES":(unsigned(m->app)<sizeof(apps)/sizeof(*apps)?apps[m->app]:"OTHER")'),
 ('v=="FILES"?int(RIO_APP_FILES):index_of(apps,v)','v=="PHONE"?int(RIO_APP_PHONE):v=="FILES"?int(RIO_APP_FILES):index_of(apps,v)')
])
edit("native/rio_gateway_host.cpp",[
 ('        const auto& f=j.at("device").at("fields");','''        if(j.contains("phone")){
          try{const auto& p=j.at("phone");const auto& c=p.at("call");auto state=c.at("state").get<std::string>();
            w.phone.connected=p.at("connected").get<bool>();w.phone.pending=p.at("pending").get<bool>();w.phone.control=c.at("control").get<bool>();
            if(!rio_phone_state_parse(state.c_str(),&w.phone.state))throw std::runtime_error("phone state");
            if(!c.at("id").is_null()){auto target=c.at("id").get<std::string>();if(target.size()>64||target.find('\\0')!=std::string::npos)throw std::runtime_error("phone ID");copy(w.phone.target_id,c.at("id"));}
            if(!rio_phone_status_valid(&w.phone))w.phone={};
          }catch(const std::exception&){w.phone={};}
        }
        const auto& f=j.at("device").at("fields");'''),
 ('                if(e.action==RIO_ACT_NOTIFICATION_READ&&!e.watch_id.empty()){','''                if((e.action==RIO_ACT_PHONE_ANSWER||e.action==RIO_ACT_PHONE_HANGUP)&&!e.watch_id.empty()){
                  json data={{"request_id",e.request_id},{"action",e.action==RIO_ACT_PHONE_ANSWER?"call.answer":"call.hangup"},{"target_id",e.watch_id},{"value",nullptr}};
                  (void)request("/v1/phone/watch/request",&data,e.remote_epoch);continue;
                }
                if(e.action==RIO_ACT_NOTIFICATION_READ&&!e.watch_id.empty()){'''),
 ('||a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT','||a==RIO_ACT_PHONE_ANSWER||a==RIO_ACT_PHONE_HANGUP||a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT'),
 ('      if((a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT)&&remote.empty())return;','''      if(a==RIO_ACT_PHONE_ANSWER||a==RIO_ACT_PHONE_HANGUP){
        if(id!=model->watch_services_seq||!(a==RIO_ACT_PHONE_ANSWER?rio_phone_can_answer(&model->watch_services.phone):rio_phone_can_hangup(&model->watch_services.phone)))return;
        remote=model->watch_services.phone.target_id;
      }
      if((a==RIO_ACT_NOTIFICATION_READ||a==RIO_ACT_TRACK_SELECT)&&remote.empty())return;''')
])
edit("device/rtos/firmware/rio_wire.h",[
 ('   int fields=field(dev,"fields");','''   int phone=field(0,"phone");
   if(phone>=0){
     RioPhoneStatus p{};int c=field(phone,"call");char state[20];int target=field(c,"id");
     bool ok=boolean(field(phone,"connected"),p.connected)&&boolean(field(phone,"pending"),p.pending)&&boolean(field(c,"control"),p.control)
       &&string(field(c,"state"),state,sizeof(state))&&rio_phone_state_parse(state,&p.state)&&target>=0;
     if(ok&&t[target].type!='n')ok=string(target,p.target_id,sizeof(p.target_id));
     if(ok&&rio_phone_status_valid(&p))w.phone=p;
   }
   int fields=field(dev,"fields");''')
])
edit("device/rtos/firmware/rio_esp_gateway.cpp",[
 ('uint32_t request_tag=0,proposal_id=0,approval_nonce=0;','uint32_t request_tag=0,proposal_id=0,approval_nonce=0,phone_nonce=0;'),
 ('         if(e.action==RIO_ACT_NOTIFICATION_READ||e.action==RIO_ACT_TRACK_SELECT||','''         if(e.action==RIO_ACT_PHONE_ANSWER||e.action==RIO_ACT_PHONE_HANGUP){
            if(online&&e.remote==epoch&&e.generation==generation.load()&&rio_phone_target_valid(e.key)){
              char json[256];int n=snprintf(json,sizeof(json),"{\\\"request_id\\\":\\\"mcu-phone-%08lx-%08lx-%08lx\\\",\\\"action\\\":\\\"%s\\\",\\\"target_id\\\":\\\"%s\\\",\\\"value\\\":null}",
                (unsigned long)request_tag,(unsigned long)e.local,(unsigned long)e.nonce,e.action==RIO_ACT_PHONE_ANSWER?"call.answer":"call.hangup",e.key);
              size_t got=0;int code=0;if(n>0&&size_t(n)<sizeof(json))(void)http("/v1/phone/watch/request",json,body.get(),got,code,e.remote);
            }
            continue;
         }
         if(e.action==RIO_ACT_NOTIFICATION_READ||e.action==RIO_ACT_TRACK_SELECT||'''),
 (' }else if(action==RIO_ACT_OPEN_ATTACHMENT||action==RIO_ACT_NOTIFICATION_READ||',''' }else if(action==RIO_ACT_PHONE_ANSWER||action==RIO_ACT_PHONE_HANGUP){
    if(!remote_epoch||!live.load()||seen_generation!=generation.load()||phone_nonce==UINT32_MAX)return;
    auto* model=rio_app_model();const auto& p=model->watch_services.phone;
    if(id!=model->watch_services_seq||!(action==RIO_ACT_PHONE_ANSWER?rio_phone_can_answer(&p):rio_phone_can_hangup(&p)))return;
    Event e{};e.remote=remote_epoch;e.local=local_epoch;e.generation=seen_generation;e.action=action;e.nonce=++phone_nonce;
    if(copy(e.key,p.target_id))(void)xQueueSend(events,&e,0);
 }else if(action==RIO_ACT_OPEN_ATTACHMENT||action==RIO_ACT_NOTIFICATION_READ||''')
])
print("RiOS Phone23 native overlay applied")

#include "rio_connect_ble.h"
#include "rio_connect_store.h"
#ifdef ARDUINO_ARCH_ESP32
#include <Arduino.h>
#include <Preferences.h>
#include <esp_bt.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <host/ble_hs.h>
#include <host/ble_gap.h>
#include <host/ble_gatt.h>
#include <host/ble_sm.h>
#include <host/ble_store.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>
#include <os/os_mbuf.h>
#include <esp_random.h>
#include <esp_mac.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <cJSON.h>
#include <lvgl.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cmath>

using namespace rio_connect;
namespace {
constexpr uint32_t PairMs=120000,FindMs=30000;
enum EventKind:uint8_t {Synced,Connected,Disconnected,Authenticated,Write,Mtu,Passkey,Subscribed,Reset};
struct Event {EventKind kind;bool ok;uint16_t conn,handle,length,mtu;uint32_t token,pass;ble_addr_t peer;uint8_t bytes[MaxFrame];};
constexpr unsigned QueueDepth=16;
StaticQueue_t control{};alignas(8) uint8_t queue_bytes[QueueDepth*sizeof(Event)]{};
QueueHandle_t queue=nullptr;
std::atomic<bool> overflow{false},radio_active{false};
uint16_t rx=0,tx=0,conn_id=0,mtu=23;uint8_t address_type=0;
ble_addr_t peer{},owner{};
bool radio_initialized_ok=false,bound=false,owner_loaded=false,connected=false,authenticated=false,subscribed=false,linked=false,advertising=false,ready=false,window=false;
uint32_t window_start=0,find_start=0,passkey=0;
bool find_on=false,wake_requested=false,battery_valid=false,speaker_available=false,passkey_visible=false,unpair_confirm=false,passkey_seen=false,manual_disconnect=false;
uint8_t battery=0;int64_t utc=0;RioConnectConfig config{};
Store store;bool store_ok=false;Reassembly frame;
char device_id[13]{},notice[96]{},wire_out[MaxMessage+1]{};
size_t out_length=0,out_offset=0;uint16_t out_index=0;uint32_t last_fragment=0,out_started=0,send_seq=0;
struct Receipt {char id[33]{},error[32]{};uint32_t hash=0;bool ok=false;};
Receipt receipts[8]{};unsigned receipt_cursor=0;uint32_t active_hash=0;bool recording_receipt=false;
uint32_t message_hash(){uint32_t h=2166136261u;for(size_t i=0;i<frame.length;++i){h^=uint8_t(frame.body[i]);h*=16777619u;}return h;}

lv_obj_t* panel=nullptr,*status=nullptr,*cards=nullptr,*pair_button=nullptr,*experiment_button=nullptr,*launch=nullptr,*toast=nullptr;
char card_text[5200]{},shown_status[256]{};uint32_t toast_start=0,last_cards_render=0;bool display_dirty=true;
static ble_uuid128_t service_uuid=BLE_UUID128_INIT(0x53,0x4f,0x49,0x52,0x44,0x4f,0xf6,0xa6,0x56,0x4a,0x68,0x58,0x01,0xd0,0xb4,0x8d);
static ble_uuid128_t rx_uuid=BLE_UUID128_INIT(0x53,0x4f,0x49,0x52,0x44,0x4f,0xf6,0xa6,0x56,0x4a,0x68,0x58,0x02,0xd0,0xb4,0x8d);
static ble_uuid128_t tx_uuid=BLE_UUID128_INIT(0x53,0x4f,0x49,0x52,0x44,0x4f,0xf6,0xa6,0x56,0x4a,0x68,0x58,0x03,0xd0,0xb4,0x8d);
bool same_peer(const ble_addr_t& a,const ble_addr_t& b){return a.type==b.type&&!memcmp(a.val,b.val,6);}
// Radio tasks: bounded copies, never touch application state or LVGL.
void post(const Event& e){if(!queue||xQueueSend(queue,&e,0)!=pdPASS)overflow=true;}
void synced(){Event e{};e.kind=Synced;post(e);}
void reset(int){Event e{};e.kind=Reset;post(e);}
int gap(ble_gap_event* p,void*){
 Event e{};ble_gap_conn_desc d{};
 switch(p->type){
 case BLE_GAP_EVENT_CONNECT:
  e.kind=Connected;e.ok=p->connect.status==0;e.conn=p->connect.conn_handle;if(e.ok&&ble_gap_conn_find(e.conn,&d)==0)e.peer=d.peer_id_addr;break;
 case BLE_GAP_EVENT_DISCONNECT:e.kind=Disconnected;e.conn=p->disconnect.conn.conn_handle;break;
 case BLE_GAP_EVENT_ENC_CHANGE:
  e.kind=Authenticated;e.conn=p->enc_change.conn_handle;
  e.ok=p->enc_change.status==0&&ble_gap_conn_find(e.conn,&d)==0&&d.sec_state.encrypted&&d.sec_state.authenticated&&d.sec_state.bonded&&d.sec_state.key_size==16;
  if(e.ok)e.peer=d.peer_id_addr;break;
 case BLE_GAP_EVENT_PASSKEY_ACTION:e.kind=Passkey;e.conn=p->passkey.conn_handle;e.pass=p->passkey.params.action;break;
 case BLE_GAP_EVENT_SUBSCRIBE:e.kind=Subscribed;e.conn=p->subscribe.conn_handle;e.handle=p->subscribe.attr_handle;e.ok=p->subscribe.cur_notify;break;
 case BLE_GAP_EVENT_MTU:e.kind=Mtu;e.conn=p->mtu.conn_handle;e.mtu=p->mtu.value;break;
 case BLE_GAP_EVENT_REPEAT_PAIRING:return BLE_GAP_REPEAT_PAIRING_IGNORE; // never silently replace a bond
 default:return 0;
 }post(e);return 0;
}
int access(uint16_t conn,uint16_t attr,ble_gatt_access_ctxt* ctxt,void*){
 if(ctxt->op!=BLE_GATT_ACCESS_OP_WRITE_CHR||attr!=rx)return BLE_ATT_ERR_READ_NOT_PERMITTED;
 ble_gap_conn_desc d{};if(ble_gap_conn_find(conn,&d)||!d.sec_state.encrypted||!d.sec_state.authenticated||!d.sec_state.bonded||d.sec_state.key_size!=16)return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
 Event e{};e.kind=Write;e.conn=conn;e.handle=attr;e.length=OS_MBUF_PKTLEN(ctxt->om);
 if(e.length>sizeof e.bytes||os_mbuf_copydata(ctxt->om,0,e.length,e.bytes))return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
 if(!queue||xQueueSend(queue,&e,0)!=pdPASS){overflow=true;return BLE_ATT_ERR_INSUFFICIENT_RES;}
 return 0;
}
ble_gatt_chr_def characteristics[3]{};
ble_gatt_svc_def services[2]{};
// Owner persistence and identity: use the existing configuration partition.
bool save(const Store& s){Preferences p;if(!p.begin("rio_connect",false,"rio_cfg"))return false;bool ok=p.putBytes("journal",&s,sizeof s)==sizeof s;p.end();if(ok)display_dirty=true;return ok;}
void load(){
 Preferences p;if(!p.begin("rio_connect",false,"rio_cfg"))return;
 size_t n=p.getBytesLength("journal");if(!n)store_ok=p.putBytes("journal",&store,sizeof store)==sizeof store;else if(n==sizeof store&&p.getBytes("journal",&store,sizeof store)==sizeof store&&store.magic==0x52434e32)store_ok=true;
 n=p.getBytesLength("owner");owner_loaded=n==0||(n==sizeof owner&&p.getBytes("owner",&owner,sizeof owner)==sizeof owner);bound=owner_loaded&&n==sizeof owner;p.end();
}
bool persist_owner(const ble_addr_t& addr){Preferences p;if(!p.begin("rio_connect",false,"rio_cfg"))return false;bool ok=p.putBytes("owner",&addr,sizeof addr)==sizeof addr;p.end();return ok;}
bool bond_exists(const ble_addr_t& addr){
 ble_addr_t list[4]{};int count=0;if(ble_store_util_bonded_peers(list,&count,4))return false;
 for(int i=0;i<count;++i)if(same_peer(list[i],addr))return true;return false;
}
bool secure_bond(const ble_addr_t& addr){
 ble_store_key_sec key{};key.peer_addr=addr;ble_store_value_sec value{};
 if(!ble_store_read_our_sec(&key,&value)&&value.sc&&value.authenticated&&value.key_size==16)return true;
 return !ble_store_read_peer_sec(&key,&value)&&value.sc&&value.authenticated&&value.key_size==16;
}
void set_note(const char* note){snprintf(notice,sizeof notice,"%s",note);wake_requested=true;}
void clear_transport(){authenticated=false;subscribed=false;linked=false;frame.reset();out_length=out_offset=0;out_index=0;send_seq=0;}
void close_connection(){manual_disconnect=true;if(connected)ble_gap_terminate(conn_id,BLE_ERR_REM_USER_CONN_TERM);clear_transport();}
void stop_window(){window=false;passkey=0;passkey_visible=false;if(advertising)ble_gap_adv_stop();advertising=false;}
void start_advertising(){
 if(!ready||!window||connected||advertising)return;
 ble_hs_adv_fields f{};f.flags=BLE_HS_ADV_F_DISC_GEN|BLE_HS_ADV_F_BREDR_UNSUP;f.uuids128=&service_uuid;f.num_uuids128=1;f.uuids128_is_complete=1;
 ble_gap_adv_params p{};p.conn_mode=BLE_GAP_CONN_MODE_UND;p.disc_mode=BLE_GAP_DISC_MODE_GEN;p.itvl_min=0x40;p.itvl_max=0x80;
 if(!ble_gap_adv_set_fields(&f)&&!ble_gap_adv_start(address_type,nullptr,BLE_HS_FOREVER,&p,gap,nullptr))advertising=true;else set_note("Advertising failed");
}
void host_task(void*){nimble_port_run();nimble_port_freertos_deinit();}
extern "C" void ble_store_config_init(void);
bool init_radio(){
 if(radio_active)return radio_initialized_ok;
 if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE||ble_hs_is_enabled())return false;
 queue=xQueueCreateStatic(QueueDepth,sizeof(Event),queue_bytes,&control);if(!queue)return false;
 if(nimble_port_init()!=0)return false;radio_active=true;
 ble_hs_cfg.reset_cb=reset;ble_hs_cfg.sync_cb=synced;
 ble_hs_cfg.sm_io_cap=BLE_HS_IO_DISPLAY_ONLY;ble_hs_cfg.sm_bonding=1;ble_hs_cfg.sm_mitm=1;ble_hs_cfg.sm_sc=1;ble_hs_cfg.sm_sc_only=1;ble_hs_cfg.sm_sec_lvl=4;
 ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;ble_hs_cfg.sm_their_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
 ble_svc_gap_init();ble_svc_gatt_init();ble_svc_gap_device_name_set("RiOS Watch");
 characteristics[0].uuid=&rx_uuid.u;characteristics[0].access_cb=access;characteristics[0].flags=BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC|BLE_GATT_CHR_F_WRITE_AUTHEN;characteristics[0].min_key_size=16;characteristics[0].val_handle=&rx;
 characteristics[1].uuid=&tx_uuid.u;characteristics[1].access_cb=access;characteristics[1].flags=BLE_GATT_CHR_F_NOTIFY|BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC|BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN;characteristics[1].min_key_size=16;characteristics[1].val_handle=&tx;
 services[0].type=BLE_GATT_SVC_TYPE_PRIMARY;services[0].uuid=&service_uuid.u;services[0].characteristics=characteristics;
 if(ble_gatts_count_cfg(services)||ble_gatts_add_svcs(services))return false;
 ble_att_set_preferred_mtu(247);
 ble_store_config_init();nimble_port_freertos_init(host_task);radio_initialized_ok=true;return true;
}
void new_id(char (&id)[33]){uint8_t b[16];esp_fill_random(b,sizeof b);for(unsigned i=0;i<16;++i)snprintf(id+2*i,3,"%02x",b[i]);}
void pair(){
 if(!owner_loaded){set_note("Binding storage unavailable");return;}
 if(window){stop_window();close_connection();set_note("Connection cancelled");return;}
 if(connected){close_connection();set_note("Disconnected");return;}
 if(!init_radio()){set_note("Bluetooth unavailable");return;}
 passkey=0;passkey_visible=false;unpair_confirm=false;manual_disconnect=false;window=true;window_start=millis();set_note(bound?"Search from your bound phone":"Choose this watch on your phone");
 start_advertising();
}
void unpair(){
 if(!bound){set_note("No phone bound");return;}
 if(!unpair_confirm){unpair_confirm=true;set_note("Tap Unpair again to confirm");return;}
 unpair_confirm=false;stop_window();close_connection();
 if(!init_radio()){set_note("Bluetooth unavailable");return;}
 Store clean;
 if(!save(clean)){set_note("Unpair storage failed");return;}
 store=clean;store_ok=true;
 Preferences p;if(!p.begin("rio_connect",false,"rio_cfg")){set_note("Unpair storage failed");return;}
 // Preserve the binding until both deletion and bond removal have succeeded.
 if(bond_exists(owner)&&ble_store_util_delete_peer(&owner)!=0){p.end();set_note("Bond removal failed");return;}
 if(!p.remove("owner")){p.end();set_note("Binding removal failed");return;}p.end();
 bound=false;owner=ble_addr_t{};for(auto& r:receipts)r=Receipt{};set_note("Phone unbound");
}
// Application protocol: replies are serialized and fragmented on UI owner.
bool send_json(const char* id,const char* op,cJSON* data){
 if(!authenticated||!subscribed||out_length||!data){cJSON_Delete(data);return false;}
 cJSON* root=cJSON_CreateObject();if(!root){cJSON_Delete(data);return false;}
 cJSON_AddNumberToObject(root,"v",1);cJSON_AddStringToObject(root,"id",id);cJSON_AddStringToObject(root,"op",op);cJSON_AddNumberToObject(root,"seq",send_seq++);cJSON_AddItemToObject(root,"data",data);
 bool ok=cJSON_PrintPreallocated(root,wire_out,sizeof wire_out,false);cJSON_Delete(root);
 if(ok){out_length=strlen(wire_out);out_offset=0;out_index=0;out_started=millis();}return ok;
}
void ack(const char* id,bool ok,const char* error=nullptr){
 if(recording_receipt){auto& r=receipts[receipt_cursor++%8];strcpy(r.id,id);r.hash=active_hash;r.ok=ok;snprintf(r.error,sizeof r.error,"%s",error?error:"invalid");}
 auto* d=cJSON_CreateObject();if(!d)return;cJSON_AddBoolToObject(d,"ok",ok);if(!ok)cJSON_AddStringToObject(d,"error",error?error:"invalid");send_json(id,"ack",d);
}
cJSON* field(cJSON* p,const char* k){return cJSON_GetObjectItemCaseSensitive(p,k);}
const char* str(cJSON* p,const char* k){auto* x=field(p,k);return cJSON_IsString(x)?x->valuestring:nullptr;}
bool number(cJSON* p,const char* k,int64_t lo,int64_t hi,int64_t& v){auto*x=field(p,k);if(!cJSON_IsNumber(x)||!std::isfinite(x->valuedouble)||x->valuedouble<lo||x->valuedouble>hi||floor(x->valuedouble)!=x->valuedouble)return false;v=(int64_t)x->valuedouble;return true;}
bool send_status(const char* id,const char* op){
 auto*d=cJSON_CreateObject();if(!d)return false;cJSON_AddStringToObject(d,"device_id",device_id);cJSON_AddStringToObject(d,"name","RiOS Watch");
 auto*c=cJSON_AddArrayToObject(d,"caps");for(const char* cap:{"status","notice"})cJSON_AddItemToArray(c,cJSON_CreateString(cap));
 if(config.clock_set)cJSON_AddItemToArray(c,cJSON_CreateString("clock"));if(speaker_available)cJSON_AddItemToArray(c,cJSON_CreateString("find"));
 if(store_ok)for(const char* cap:{"card","reminder","experiment"})cJSON_AddItemToArray(c,cJSON_CreateString(cap));
 if(battery_valid)cJSON_AddNumberToObject(d,"battery",battery);if(utc>0)cJSON_AddNumberToObject(d,"utc",utc);
 return send_json(id,op,d);
}
bool decode_item(cJSON*d,bool card,bool deleted,Item& item){
 const char* id=str(d,"item_id");int64_t version;if(!id_valid(id)||!number(d,"version",1,2147483647,version))return false;
 strcpy(item.id,id);item.version=version;item.kind=card?1:2;item.deleted=deleted;if(deleted)return true;
 const char* title=str(d,"title");if(!text_valid(title,64))return false;strcpy(item.title,title);
 if(!card){if(!number(d,"due_utc",1704067200,4102444799LL,item.utc))return false;item.shown=utc>0&&item.utc<=utc;return true;}
 int64_t position;if(!number(d,"expires_utc",0,4102444799LL,item.utc)||!number(d,"position",0,255,position))return false;
 item.position=position;auto* lines=field(d,"lines");if(!cJSON_IsArray(lines))return false;int n=cJSON_GetArraySize(lines);if(n<1||n>3)return false;item.count=n;
 for(int i=0;i<n;++i){auto*x=cJSON_GetArrayItem(lines,i);if(!cJSON_IsString(x)||!text_valid(x->valuestring,100))return false;strcpy(item.lines[i],x->valuestring);}return true;
}
char experiment_request[33]{},experiment_request_task[33]{};
void experiment(){
 if(!linked||!store_ok){set_note("Connect the phone first");return;}
 if(out_length){set_note("Bluetooth busy; try again");return;}
 auto* task=store.active();
 // A user tap retries an unconfirmed create using the same persisted task ID.
 // Android stores by task ID, so a lost receipt cannot create a duplicate.
 if(!task||task->received){
  Store before=store;task=store.allocate_experiment();
  if(!task){set_note("Experiment history full");return;}
  new_id(task->id);
  if(!save(store)){store=before;set_note("Experiment storage failed");return;}
 }
 strcpy(experiment_request_task,task->id);
 new_id(experiment_request);auto*d=cJSON_CreateObject();if(!d){set_note("Experiment send unavailable");return;}
 cJSON_AddStringToObject(d,"task_id",task->id);cJSON_AddStringToObject(d,"title","Experiment record");
 if(send_json(experiment_request,"experiment.create",d))set_note("Waiting for phone receipt");else set_note("Experiment send unconfirmed");
}
void handle_message(){
 if(strstr(frame.body,"\\u0000"))return; // reject escaped NUL before JSON string processing
 const char* end=nullptr;cJSON* r=cJSON_ParseWithLengthOpts(frame.body,frame.length+1,&end,true);if(!r)return;
 auto*d=field(r,"data");const char* id=str(r,"id"),*op=str(r,"op");int64_t version,seq;
 if(!cJSON_IsObject(r)||!id_valid(id)||!op||!number(r,"v",1,1,version)||!number(r,"seq",0,2147483647,seq)||!cJSON_IsObject(d)){cJSON_Delete(r);return;}
 const bool mutating=strcmp(op,"hello")&&strcmp(op,"status.get")&&strcmp(op,"ack");
 if(linked&&mutating){
  active_hash=message_hash();
  for(const auto& old:receipts)if(!strcmp(old.id,id)){
   ack(id,old.hash==active_hash&&old.ok,old.hash==active_hash?old.error:"conflict");cJSON_Delete(r);return;
  }
  recording_receipt=true;
 }
 if(!strcmp(op,"hello")){linked=send_status(id,"hello_ack");if(linked){stop_window();set_note("Phone linked");}else close_connection();}
 else if(!linked)ack(id,false,"not_linked");
 else if(!strcmp(op,"status.get"))send_status(id,"status");
 else if(!strcmp(op,"clock.set")){
  int64_t time,offset;const bool ok=config.clock_set&&number(d,"utc",1704067200,4102444799LL,time)&&number(d,"offset_min",-720,840,offset)&&config.clock_set(time,offset);ack(id,ok,"clock_failed");
 }
 else if(!strcmp(op,"find.set")){
  auto*x=field(d,"on");if(!cJSON_IsBool(x)||(cJSON_IsTrue(x)&&!speaker_available))ack(id,false,"unsupported");else{find_on=cJSON_IsTrue(x);find_start=millis();set_note(find_on?"Phone is locating watch":"Find stopped");ack(id,true);}
 }
 else if(!strcmp(op,"notice.test")){set_note("Test notification from phone");ack(id,true);}
 else if(!strcmp(op,"notice.event")){const char* source=str(d,"source");if(text_valid(source,64)){set_note(source);ack(id,true);}else ack(id,false,"invalid");}
 else if(!strcmp(op,"card.upsert")||!strcmp(op,"card.delete")||!strcmp(op,"reminder.upsert")||!strcmp(op,"reminder.delete")){
  Item item{};if(!store_ok||!decode_item(d,op[0]=='c',strstr(op,"delete")!=nullptr,item))ack(id,false,"invalid");
  else{auto res=store.apply(item,save);ack(id,res==StoreResult::Accepted||res==StoreResult::Replay,res==StoreResult::Full?"capacity":res==StoreResult::Stale?"stale":res==StoreResult::Conflict?"conflict":"storage");}
 }
 else if(!strcmp(op,"ack")&&!strcmp(id,experiment_request)){
  auto* task=store.find_experiment(experiment_request_task);
  if(task&&cJSON_IsTrue(field(d,"ok"))){auto before=*task;task->received=true;if(save(store))set_note("Phone received experiment");else{*task=before;set_note("Receipt storage failed");}}else set_note("Phone rejected experiment");
  experiment_request[0]=0;
 }
 else if(!strcmp(op,"experiment.result")){
  const char* task_id=str(d,"task_id");auto* task=store.find_experiment(task_id);int64_t ver,pending;bool ok=store_ok&&task&&number(d,"version",1,2147483647,ver)&&number(d,"pending_fields",0,255,pending)&&ver>=task->version;
  if(ok&&ver==task->version)ok=task->pending==pending;
  else if(ok){auto before=*task;task->version=ver;task->pending=pending;task->received=true;ok=save(store);if(!ok)*task=before;else set_note("Experiment result ready");}
  ack(id,ok,task?"stale_or_conflict":"unknown_task");
 }
 else ack(id,false,"unsupported");
 recording_receipt=false;cJSON_Delete(r);
}
// Process ordered connection and security events outside Bluetooth callbacks.
void event(const Event& e){
 switch(e.kind){
 case Synced:ready=ble_hs_id_infer_auto(0,&address_type)==0;start_advertising();break;
 case Reset:ready=false;connected=false;clear_transport();stop_window();set_note("Bluetooth reset");break;
 case Connected:
  advertising=false;
  if(!e.ok){start_advertising();break;}
  if(connected||!window){ble_gap_terminate(e.conn,BLE_ERR_REM_USER_CONN_TERM);break;}
  conn_id=e.conn;peer=e.peer;connected=true;mtu=23;manual_disconnect=false;passkey_seen=false;clear_transport();
  // A resolvable private address may not be resolved until security completes.
  // The authenticated event below checks the actual identity and secure bond.
  if(!bound&&bond_exists(peer)){ble_store_util_delete_peer(&peer);close_connection();set_note("Stale bond removed; try pairing again");break;}
  {int rc=ble_gap_security_initiate(conn_id);if(rc&&rc!=BLE_HS_EALREADY)close_connection();}break;
 case Disconnected:
  if(e.conn==conn_id){const bool restart=panel&&bound&&!manual_disconnect;connected=false;clear_transport();stop_window();find_on=false;set_note("Phone disconnected");
    if(restart){window=true;window_start=millis();start_advertising();}}
  break;
 case Passkey:
  if(connected&&e.conn==conn_id&&window&&!bound&&e.pass==BLE_SM_IOACT_DISP){
   passkey=esp_random()%1000000;passkey_visible=true;passkey_seen=true;wake_requested=true;
   ble_sm_io input{};input.action=BLE_SM_IOACT_DISP;input.passkey=passkey;if(ble_sm_inject_io(conn_id,&input))close_connection();
  }else close_connection();break;
 case Authenticated:
  if(!connected||conn_id!=e.conn||(!window&&!authenticated)||!e.ok||!secure_bond(e.peer)||(bound&&!same_peer(owner,e.peer))||(!bound&&!passkey_seen)){
   if(!bound&&e.ok&&bond_exists(e.peer))ble_store_util_delete_peer(&e.peer);close_connection();break;}
  if(!bound){if(!persist_owner(e.peer)){ble_store_util_delete_peer(&e.peer);close_connection();break;}owner=e.peer;bound=true;}
  authenticated=true;passkey=0;passkey_visible=false;break;
 case Mtu:if(connected&&e.conn==conn_id)mtu=std::min<uint16_t>(247,std::max<uint16_t>(23,e.mtu));break;
 case Subscribed:
  if(connected&&e.conn==conn_id&&e.handle==tx){subscribed=e.ok;if(!subscribed){linked=false;frame.reset();out_length=0;}}
  break;
 case Write:
  if(!connected||e.conn!=conn_id||!authenticated)break;
  if(e.handle==rx&&subscribed){if(out_length){close_connection();break;}if(frame.accept(e.bytes,e.length,millis())==FrameResult::Complete){handle_message();frame.reset();}}
  break;
 }
}
// Local owner-only controls and offline content; no Gateway authorization path.
void close_panel(lv_event_t*){unpair_confirm=false;if(window&&!linked){stop_window();close_connection();}if(panel){lv_obj_delete(panel);panel=nullptr;status=cards=pair_button=experiment_button=nullptr;display_dirty=true;shown_status[0]=0;}}
void pair_click(lv_event_t*){pair();}
void unpair_click(lv_event_t*){unpair();}
void experiment_click(lv_event_t*){experiment();}
void find_stop_click(lv_event_t*){find_on=false;set_note("Find stopped");}
lv_obj_t* button(lv_obj_t* p,const char* title,lv_event_cb_t cb){auto*b=lv_button_create(p);lv_obj_set_size(b,150,40);auto*l=lv_label_create(b);lv_label_set_text(l,title);lv_obj_center(l);lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;}
void open_panel(lv_event_t*){
 if(panel)return;
 display_dirty=true;
 if(launch){auto* label=lv_obj_get_child(launch,0);if(label)lv_label_set_text(label,"Connect");}
 panel=lv_obj_create(lv_layer_top());lv_obj_set_size(panel,310,350);lv_obj_center(panel);lv_obj_set_style_bg_color(panel,lv_color_hex(0x101827),0);lv_obj_set_style_bg_opa(panel,LV_OPA_COVER,0);
 lv_obj_set_flex_flow(panel,LV_FLEX_FLOW_COLUMN);lv_obj_set_flex_align(panel,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);lv_obj_set_style_pad_row(panel,5,0);
 status=lv_label_create(panel);lv_obj_set_width(status,270);lv_label_set_long_mode(status,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_color(status,lv_color_white(),0);
 pair_button=button(panel,"Pair / disconnect",pair_click);experiment_button=button(panel,"New experiment",experiment_click);button(panel,"Stop find",find_stop_click);button(panel,"Unpair phone",unpair_click);
 cards=lv_label_create(panel);lv_obj_set_width(cards,270);lv_label_set_long_mode(cards,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_color(cards,lv_color_white(),0);
 button(panel,"Close",close_panel);
}
}
void rio_connect_ui_begin(const RioConnectConfig& cfg){
 config=cfg;load();uint8_t mac[6]{};esp_read_mac(mac,ESP_MAC_WIFI_STA);for(unsigned i=0;i<6;++i)snprintf(device_id+i*2,3,"%02x",mac[i]);
 launch=button(lv_layer_top(),"Connect",open_panel);lv_obj_set_size(launch,82,32);lv_obj_align(launch,LV_ALIGN_TOP_MID,0,24);
}
bool rio_connect_ui_poll(uint32_t now,bool valid,uint8_t pct,int64_t clock,bool speaker){
 battery_valid=valid;battery=pct;utc=clock;speaker_available=config.speaker&&speaker;
 if(overflow.exchange(false)){close_connection();stop_window();set_note("Bluetooth queue overflow");}
 if(queue){Event e{};for(unsigned i=0;i<16&&xQueueReceive(queue,&e,0)==pdPASS;++i)event(e);}
 // A callback or LVGL click may have started a deadline after the runtime
 // captured its tick. Sample this same monotonic clock AFTER applying events.
 now=millis();
 frame.expire(now);
 if(window&&now-window_start>=PairMs){stop_window();close_connection();set_note("Connection timed out");}
 if(find_on&&now-find_start>=FindMs){find_on=false;set_note("Find timed out");}
 if(out_length&&uint32_t(now-out_started)>=5000){close_connection();set_note("Bluetooth response timeout");}
 if(out_length&&authenticated&&subscribed&&uint32_t(now-last_fragment)>=12){
  uint8_t pkt[MaxFrame];size_t n=std::min<size_t>(mtu-7,out_length-out_offset);
  pkt[0]=1;pkt[1]=(out_offset==0?1:0)|(out_offset+n==out_length?2:0);pkt[2]=out_index>>8;pkt[3]=out_index;
  memcpy(pkt+4,wire_out+out_offset,n);
  auto* packet=ble_hs_mbuf_from_flat(pkt,n+4);
  if(packet&&!ble_gatts_notify_custom(conn_id,tx,packet)){out_offset+=n;++out_index;if(out_offset==out_length)out_length=0;}
  last_fragment=now;
 }
 if(store_ok&&utc>0)for(auto& x:store.items)if(x.kind==2&&x.version&&!x.deleted&&!x.shown&&x.utc<=utc){x.shown=true;if(save(store))set_note(x.title);else x.shown=false;}
 if(experiment_button){auto* label=lv_obj_get_child(experiment_button,0);auto* task=store.active();const char* title=task&&!task->received?"Retry experiment":"New experiment";if(strcmp(lv_label_get_text(label),title))lv_label_set_text(label,title);}
 if(status){char buf[256];if(passkey_visible)snprintf(buf,sizeof buf,"Pairing code: %06lu\n%s",(unsigned long)passkey,notice);else snprintf(buf,sizeof buf,"%s · %s\n%s",linked?"Linked":window?"Connecting":"Offline",bound?"Bound":"Unbound",notice);if(strcmp(shown_status,buf)){strcpy(shown_status,buf);lv_label_set_text(status,buf);}}
 if(cards&&(display_dirty||now-last_cards_render>=1000)){display_dirty=false;last_cards_render=now;auto& buf=card_text;size_t used=0;buf[0]=0;for(const auto& task:store.experiments)if(task.id[0]&&used<sizeof buf-1){
   int n=task.version?snprintf(buf+used,sizeof buf-used,"Experiment %.6s · v%lu · %u to check\n",task.id,(unsigned long)task.version,task.pending):snprintf(buf+used,sizeof buf-used,"Experiment %.6s · %s\n",task.id,task.received?"Phone received":"Receipt unconfirmed");
   if(n>0)used=std::min(sizeof buf-1,used+(size_t)n);
  }
  for(unsigned pos=0;pos<256&&used<sizeof buf-1;++pos)for(const auto& x:store.items)if(x.kind==1&&x.position==pos&&store.visible(x,utc)&&used<sizeof buf-1){
   int n=snprintf(buf+used,sizeof buf-used,"%s\n",x.title);if(n>0)used=std::min(sizeof buf-1,used+(size_t)n);
   for(unsigned j=0;j<x.count&&used<sizeof buf-1;++j){n=snprintf(buf+used,sizeof buf-used,"%s\n",x.lines[j]);if(n>0)used=std::min(sizeof buf-1,used+(size_t)n);}
  }
  for(const auto& x:store.items)if(x.kind==2&&x.version&&!x.deleted&&!x.shown&&used<sizeof buf-1){
   time_t seconds=time_t(x.utc);tm due{};gmtime_r(&seconds,&due);
   int n=snprintf(buf+used,sizeof buf-used,"Reminder: %s · %02d/%02d %02d:%02d UTC\n",x.title,due.tm_mon+1,due.tm_mday,due.tm_hour,due.tm_min);
   if(n>0)used=std::min(sizeof buf-1,used+(size_t)n);
  }
  if(strcmp(lv_label_get_text(cards),buf))lv_label_set_text(cards,buf);
 }
 bool wake=wake_requested;wake_requested=false;
 if(wake&&!panel&&launch){
  auto* label=lv_obj_get_child(launch,0);if(label)lv_label_set_text(label,"Connect •");
  if(!toast){toast=lv_label_create(lv_layer_top());lv_obj_set_width(toast,230);lv_label_set_long_mode(toast,LV_LABEL_LONG_WRAP);lv_obj_set_style_bg_color(toast,lv_color_hex(0x101827),0);lv_obj_set_style_bg_opa(toast,LV_OPA_COVER,0);lv_obj_set_style_pad_all(toast,8,0);lv_obj_set_style_text_color(toast,lv_color_white(),0);lv_obj_align(toast,LV_ALIGN_BOTTOM_MID,0,-45);}
  lv_label_set_text(toast,notice);toast_start=now;
 }
 if(toast&&now-toast_start>=5000){lv_obj_delete(toast);toast=nullptr;}
 return wake;
}
bool rio_connect_ringing(uint32_t){return find_on&&uint32_t(millis()-find_start)<FindMs;}
void rio_connect_ui_end(){stop_window();close_connection();find_on=false;if(panel)close_panel(nullptr);if(launch){lv_obj_delete(launch);launch=nullptr;}if(toast){lv_obj_delete(toast);toast=nullptr;}}
bool rio_connect_ble_active(){return radio_active;}
#endif

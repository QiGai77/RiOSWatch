#pragma once
#include "rio_documents.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <memory>
namespace rio_doc_wire {
constexpr size_t MAX_BODY=16384,MAX_TOKENS=512;
struct Token {uint16_t begin,end,next;char type;};
class Parser {
 const char* p;size_t n,pos=0;uint16_t used=0;Token t[MAX_TOKENS]{};
 static bool digit(char x){return x>='0'&&x<='9';}
 static int hex(char x){return digit(x)?x-'0':x>='a'&&x<='f'?x-'a'+10:x>='A'&&x<='F'?x-'A'+10:-1;}
 void ws(){while(pos<n&&(p[pos]==' '||p[pos]=='\n'||p[pos]=='\r'||p[pos]=='\t'))++pos;}
 bool string_scan(){
   if(pos>=n||p[pos++]!='"')return false;
   while(pos<n){unsigned char c=p[pos++];if(c=='"')return true;if(c<32)return false;
      if(c=='\\'){if(pos>=n)return false;c=p[pos++];if(c=='u'){for(int i=0;i<4;i++)if(pos>=n||hex(p[pos++])<0)return false;}
      else if(!strchr("\\\"/bfnrt",c))return false;}}
   return false;
 }
 bool value(unsigned depth){
   ws();if(depth>12||pos>=n||used>=MAX_TOKENS)return false;
   auto id=used++; t[id].begin=pos; char c=p[pos];t[id].type=c;
   if(c=='{'||c=='['){
      ++pos;ws();char close=c=='{'?'}':']';
      if(pos<n&&p[pos]==close)++pos;
      else for(;;){
         if(c=='{'){ws();if(pos>=n||p[pos]!='"'||!value(depth+1))return false;ws();if(pos>=n||p[pos++]!=':')return false;}
         if(!value(depth+1))return false;ws();if(pos>=n)return false;
         if(p[pos]==close){++pos;break;}if(p[pos++]!=',')return false;
      }
   }else if(c=='"'){if(!string_scan())return false;}
   else if(c=='t'||c=='f'||c=='n'){const char* k=c=='t'?"true":c=='f'?"false":"null";size_t len=strlen(k);if(n-pos<len||memcmp(p+pos,k,len))return false;pos+=len;}
   else {
      t[id].type='0';if(c=='-')++pos;if(pos>=n||!digit(p[pos]))return false;
      if(p[pos]=='0')++pos;else while(pos<n&&digit(p[pos]))++pos;
      if(pos<n&&p[pos]=='.'){++pos;if(pos>=n||!digit(p[pos]))return false;while(pos<n&&digit(p[pos]))++pos;}
      if(pos<n&&(p[pos]=='e'||p[pos]=='E')){++pos;if(pos<n&&(p[pos]=='+'||p[pos]=='-'))++pos;if(pos>=n||!digit(p[pos]))return false;while(pos<n&&digit(p[pos]))++pos;}
   }
   t[id].end=pos;t[id].next=used;return true;
 }
 bool string(int i,char* out,size_t cap,bool sanitize=false)const{
   if(i<0||i>=used||t[i].type!='"'||!cap)return false;
   size_t a=t[i].begin+1,b=t[i].end-1,k=0;
   while(a<b){unsigned char c=p[a++];uint32_t code=c;
      if(c=='\\'){c=p[a++];if(c=='u'){code=0;for(int j=0;j<4;j++)code=code*16+hex(p[a++]);
         if(code>=0xd800&&code<=0xdbff){if(a+6>b||p[a++]!='\\'||p[a++]!='u')return false;uint32_t low=0;for(int j=0;j<4;j++)low=low*16+hex(p[a++]);if(low<0xdc00||low>0xdfff)return false;code=0x10000+((code-0xd800)<<10)+(low-0xdc00);}
         if(code>=0xdc00&&code<=0xdfff)return false;
         unsigned char bytes[4];size_t len=0;if(code<128)bytes[len++]=code;else if(code<2048){bytes[len++]=0xc0|(code>>6);bytes[len++]=0x80|(code&63);}else if(code<65536){bytes[len++]=0xe0|(code>>12);bytes[len++]=0x80|((code>>6)&63);bytes[len++]=0x80|(code&63);}else{bytes[len++]=0xf0|(code>>18);bytes[len++]=0x80|((code>>12)&63);bytes[len++]=0x80|((code>>6)&63);bytes[len++]=0x80|(code&63);}
         if(sanitize&&(code==9||code==10||code==13)){bytes[0]=' ';len=1;code=32;}if(code<32||code==127||k+len>=cap)return false;for(size_t j=0;j<len;j++)out[k++]=bytes[j];continue;
      }else if(sanitize&&(c=='n'||c=='t'||c=='r'))c=' ';else if(c!='"'&&c!='\\'&&c!='/')return false;
      }else if(c>=0x80){
         // The gateway sends raw UTF-8 as well as escaped Unicode. Validate
         // complete scalars before copying bytes to the native LVGL label.
         const size_t first=a-1;unsigned more;uint32_t min;
         if((code&0xe0)==0xc0){code&=31;more=1;min=0x80;}
         else if((code&0xf0)==0xe0){code&=15;more=2;min=0x800;}
         else if((code&0xf8)==0xf0){code&=7;more=3;min=0x10000;}
         else return false;
         if(a+more>b)return false;
         while(more--){unsigned char tail=p[a++];if((tail&0xc0)!=0x80)return false;code=(code<<6)|(tail&63);}
         if(code<min||code>0x10ffff||(code>=0xd800&&code<=0xdfff))return false;
         const size_t len=a-first;if(k+len>=cap)return false;memcpy(out+k,p+first,len);k+=len;continue;
      }
      if(c<32||c==127||k+1>=cap)return false;out[k++]=c;
   }
   out[k]=0;return true;
 }
 int field(int object,const char* key)const{
   if(object<0||object>=used||t[object].type!='{')return -1;
   int result=-1;char buf[64];
   for(int i=object+1;i<t[object].next;){int v=t[i].next;if(v>=t[object].next)return -1;
      if(string(i,buf,sizeof(buf))&&!strcmp(buf,key)){if(result>=0)return -2;result=v;}
      i=t[v].next;
   }return result;
 }
 bool num(int i,int64_t& out)const{
   if(i<0||i>=used||t[i].type!='0')return false;size_t a=t[i].begin,b=t[i].end;bool neg=p[a]=='-';if(neg)++a;uint64_t v=0;
   for(;a<b;a++){if(!digit(p[a])||v>4294967295ULL)return false;v=v*10+uint64_t(p[a]-'0');}if(v>4294967295ULL)return false;out=neg?-int64_t(v):int64_t(v);return true;
 }
 bool u32(int obj,const char* key,uint32_t& x)const{int64_t a;if(!num(field(obj,key),a)||a<0)return false;x=a;return true;}
 bool boolean(int i,bool& x)const{if(i<0||i>=used)return false;if(t[i].type=='t'){x=true;return true;}if(t[i].type=='f'){x=false;return true;}return false;}
 bool parse(){if(!p||!n||n>MAX_BODY||!value(0))return false;ws();return pos==n&&t[0].type=='{';}
public:
 Parser(const char* body,size_t size):p(body),n(size){}

 bool root(uint32_t expected,char* id){uint32_t ep;return parse()&&u32(0,"session_epoch",ep)&&ep==expected&&string(field(0,"root_id"),id,33)&&valid_id(id);}
 static bool valid_id(const char* s,bool empty=false){size_t n=strnlen(s,33);if(!n)return empty;if(n!=32)return false;for(unsigned i=0;i<n;i++)if(!(digit(s[i])||(s[i]>='a'&&s[i]<='f')))return false;return true;}
 static RioDocKind kind(const char* x){if(!strcmp(x,"directory"))return RIO_DOC_DIR;if(!strcmp(x,"pdf"))return RIO_DOC_PDF;if(!strcmp(x,"word"))return RIO_DOC_WORD;if(!strcmp(x,"slides"))return RIO_DOC_SLIDES;if(!strcmp(x,"sheet"))return RIO_DOC_SHEET;if(!strcmp(x,"image"))return RIO_DOC_IMAGE;if(!strcmp(x,"code"))return RIO_DOC_CODE;if(!strcmp(x,"text"))return RIO_DOC_TEXT;return RIO_DOC_OTHER;}
 bool list(uint32_t expected,RioDocList& out){
  if(!parse())return false;RioDocList r{};uint32_t ep,p,pages,total;
  if(!u32(0,"session_epoch",ep)||ep!=expected||!string(field(0,"directory_id"),r.id,sizeof r.id)||!valid_id(r.id)||!u32(0,"page",p)||!u32(0,"pages",pages)||!pages||pages>512||p>=pages||!u32(0,"total",total)||total>512)return false;
  r.page=p;r.pages=pages;r.total=total;int parent=field(0,"parent_id");if(parent<0)return false;if(t[parent].type!='n'&&(!string(parent,r.parent,sizeof r.parent)||!valid_id(r.parent)))return false;
  int a=field(0,"entries");if(a<0||t[a].type!='[')return false;
  for(int i=a+1;i<t[a].next;i=t[i].next){
   if(r.count>=RIO_DOC_ROWS||t[i].type!='{')return false;auto& e=r.entries[r.count++];char k[24];
   if(!string(field(i,"id"),e.id,sizeof e.id)||!valid_id(e.id)||!string(field(i,"display_name"),e.name,sizeof e.name)||!*e.name||
      !string(field(i,"kind"),k,sizeof k)||!u32(i,"size",e.size)||!boolean(field(i,"previewable"),e.previewable))return false;
   e.kind=kind(k);if(e.kind==RIO_DOC_DIR&&e.previewable)return false;
   for(unsigned j=0;j+1<r.count;j++)if(!strcmp(r.entries[j].id,e.id))return false;
  }out=r;return true;
 }
 bool manifest(uint32_t expected,RioDocManifest& out){
  if(!parse())return false;RioDocManifest r{};uint32_t ep,pages;char k[24];
  if(!u32(0,"session_epoch",ep)||ep!=expected||!u32(0,"task_id",r.task)||!r.task||!u32(0,"attachment_id",r.attachment)||!r.attachment||
     !u32(0,"pages",pages)||!pages||pages>64||!string(field(0,"display_name"),r.name,sizeof r.name)||!*r.name||
     !string(field(0,"sha256"),r.sha256,sizeof r.sha256)||strlen(r.sha256)!=64||!string(field(0,"kind"),k,sizeof k))return false;
  for(unsigned i=0;i<64;i++)if(!(digit(r.sha256[i])||(r.sha256[i]>='a'&&r.sha256[i]<='f')))return false;
  r.pages=pages;r.kind=kind(k);if(r.kind==RIO_DOC_DIR||r.kind==RIO_DOC_OTHER)return false;out=r;return true;
 }
 bool summary(uint32_t expected,RioDocSummary& out){
  if(!parse())return false;RioDocSummary r{};uint32_t ep,pages;char k[24];bool ok=false;
  if(!boolean(field(0,"ok"),ok)||!ok||!u32(0,"session_epoch",ep)||ep!=expected||!u32(0,"task_id",r.task)||!r.task||!u32(0,"attachment_id",r.attachment)||!r.attachment||
     !u32(0,"pages",pages)||!pages||pages>64||!string(field(0,"kind"),k,sizeof k)||!string(field(0,"sha256"),r.sha256,sizeof r.sha256)||strlen(r.sha256)!=64||
     !string(field(0,"snippet"),r.snippet,sizeof r.snippet,true)||!boolean(field(0,"handoff_recommended"),r.handoff_recommended))return false;
  for(unsigned i=0;i<64;++i)if(!(digit(r.sha256[i])||(r.sha256[i]>='a'&&r.sha256[i]<='f')))return false;
  r.pages=pages;r.kind=kind(k);if(r.kind==RIO_DOC_DIR||r.kind==RIO_DOC_OTHER)return false;out=r;return true;
 }
};
inline bool number(const char* text,uint32_t& out){if(!text||!*text)return false;uint64_t n=0;for(const char* p=text;*p;p++){if(*p<'0'||*p>'9')return false;n=n*10+(*p-'0');if(n>0xffffffff)return false;}out=n;return true;}
struct Result {RioDocRequest request{};RioDocList list{};RioDocManifest manifest{};RioDocSummary summary{};RioDocFrame frame{};char root[33]{};bool ok=false;};
inline bool request_path(const RioDocRequest& r,const char* key,char* path,size_t pathcap,char* body,size_t bodycap){
 if(!r.epoch||!r.nonce||!path||!body||!key||!strnlen(key,81)||strnlen(key,81)>80)return false;for(const char* c=key;*c;c++)if(!((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9')||*c=='-'||*c=='_'||*c=='.'))return false;int n=-1;body[0]=0;
 const char* scope=r.resource?"resource":"task";
 switch(r.op){
 case RIO_DOC_ROOT:n=snprintf(path,pathcap,"/v1/documents/root");break;
 case RIO_DOC_LIST:if(!Parser::valid_id(r.node))return false;n=snprintf(path,pathcap,"/v1/documents/directory/%s?page=%u&limit=4",r.node,r.page);break;
 case RIO_DOC_OPEN:if(!Parser::valid_id(r.node))return false;n=snprintf(path,pathcap,"/v1/documents/open");{int m=snprintf(body,bodycap,"{\"node_id\":\"%s\",\"request_id\":\"%s\"}",r.node,key);if(m<0||size_t(m)>=bodycap)return false;}break;
 case RIO_DOC_MANIFEST:if(!r.task||!r.attachment)return false;n=snprintf(path,pathcap,"/v1/documents/%s/%lu/%lu/manifest",scope,(unsigned long)r.task,(unsigned long)r.attachment);break;
 case RIO_DOC_SUMMARY:if(!r.task||!r.attachment)return false;n=snprintf(path,pathcap,"/v1/documents/%s/%lu/%lu/summary",scope,(unsigned long)r.task,(unsigned long)r.attachment);break;
 case RIO_DOC_PAGE:if(!r.task||!r.attachment||r.zoom<1||r.zoom>3||r.x>=r.zoom||r.y>=r.zoom||(r.size!=160&&r.size!=240&&r.size!=320&&r.size!=466))return false;
  n=snprintf(path,pathcap,"/v1/documents/%s/%lu/%lu/page?page=%u&zoom=%u&x=%u&y=%u&size=%u&format=rgb565",scope,(unsigned long)r.task,(unsigned long)r.attachment,r.page,r.zoom,r.x,r.y,r.size);break;
 default:return false;
 }return n>=0&&size_t(n)<pathcap;
}
inline bool decode(Result& result,const char* data,size_t len,uint32_t remote){
 std::unique_ptr<Parser> p(new(std::nothrow) Parser(data,len));if(!p)return false;
 switch(result.request.op){case RIO_DOC_ROOT:return p->root(remote,result.root);case RIO_DOC_LIST:return p->list(remote,result.list);case RIO_DOC_OPEN:case RIO_DOC_MANIFEST:return p->manifest(remote,result.manifest);case RIO_DOC_SUMMARY:return p->summary(remote,result.summary);default:return false;}
}
struct FrameHeaders {const char* epoch;const char* task;const char* attachment;const char* page;const char* pages;const char* zoom;const char* x;const char* y;const char* width;const char* height;const char* sha;};
inline bool frame(Result& result,const FrameHeaders& h,uint32_t remote,size_t bytes,bool verified){
 uint32_t ep,tid,aid,p,ps,z,x,y,w,ht;const auto& r=result.request;
 if(!verified||!h.sha||strlen(h.sha)!=64||!number(h.epoch,ep)||ep!=remote||!number(h.task,tid)||tid!=r.task||!number(h.attachment,aid)||aid!=r.attachment||
 !number(h.page,p)||p!=r.page||!number(h.pages,ps)||!ps||ps>64||p>=ps||!number(h.zoom,z)||z!=r.zoom||!number(h.x,x)||x!=r.x||!number(h.y,y)||y!=r.y||
 !number(h.width,w)||w!=r.size||!number(h.height,ht)||ht!=r.size||bytes!=uint32_t(r.size)*r.size*2)return false;
 result.frame={ep,tid,aid,uint16_t(p),uint16_t(ps),uint16_t(w),uint16_t(ht),uint8_t(z),uint8_t(x),uint8_t(y),uint32_t(bytes),true};return true;
}
inline void apply(const Result& r,const uint8_t* pixels=nullptr){
 if(!r.ok){rio_documents_error(&r.request,"Preview unavailable");return;}
 bool ok=false;switch(r.request.op){case RIO_DOC_ROOT:ok=rio_documents_root_result(&r.request,r.root);break;case RIO_DOC_LIST:ok=rio_documents_list_result(&r.request,&r.list);break;case RIO_DOC_OPEN:case RIO_DOC_MANIFEST:ok=rio_documents_manifest_result(&r.request,&r.manifest);break;case RIO_DOC_SUMMARY:ok=rio_documents_summary_result(&r.request,&r.summary);break;case RIO_DOC_PAGE:ok=rio_documents_frame_result(&r.request,&r.frame,pixels);break;default:break;}
 if(!ok)rio_documents_error(&r.request,"Invalid preview response");
}
} // namespace rio_doc_wire

#pragma once
#include <stdint.h>
struct RioDocumentRequest {uint32_t epoch=0,task=0,attachment=0,nonce=0;uint16_t page=0,size=160;uint8_t zoom=1,x=0,y=0;};
struct RioDocumentReply {RioDocumentRequest request;uint16_t width=0,height=0;uint32_t bytes=0;bool sha_verified=false;};
// UI-thread state; network worker verifies SHA and identity headers, then UI copies and releases buffer.
class RioDocumentView {
 RioDocumentRequest cur{};uint16_t pages=0;uint32_t counter=0;bool active=false,pending=false;
public:
 bool open(uint32_t epoch,uint32_t task,uint32_t attachment,uint16_t total){
  close();if(!epoch||!task||!attachment||!total||total>64)return false;
  cur={};cur.epoch=epoch;cur.task=task;cur.attachment=attachment;pages=total;active=true;return true;
 }
 void close(){active=false;pending=false;cur={};pages=0;}
 void disconnect(){close();}
 bool request(uint16_t page,uint8_t zoom,uint8_t x,uint8_t y,uint16_t size,RioDocumentRequest& out){
  if(!active||page>=pages||zoom<1||zoom>3||x>=zoom||y>=zoom||(size!=160&&size!=240&&size!=320&&size!=466)||counter==UINT32_MAX)return false;
  cur.page=page;cur.zoom=zoom;cur.x=x;cur.y=y;cur.size=size;cur.nonce=++counter;pending=true;out=cur;return true;
 }
 bool accept(const RioDocumentReply& r){
  const auto& q=r.request;
  if(!active||!pending||!r.sha_verified||r.width!=cur.size||r.height!=cur.size||r.bytes!=uint32_t(cur.size)*cur.size*2||
   q.epoch!=cur.epoch||q.task!=cur.task||q.attachment!=cur.attachment||q.nonce!=cur.nonce||q.page!=cur.page||
   q.zoom!=cur.zoom||q.x!=cur.x||q.y!=cur.y||q.size!=cur.size)return false;
  pending=false;return true;
 }
};

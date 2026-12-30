#include "rio_ota.h"
#include <cstring>
#include <cstdio>
namespace {
uint32_t le32(const uint8_t* b){return uint32_t(b[0])|(uint32_t(b[1])<<8)|(uint32_t(b[2])<<16)|(uint32_t(b[3])<<24);}
bool board_ok(const char* b,size_t n){if(!b||!n||n>32)return false;for(size_t i=0;i<n;i++){unsigned char c=b[i];if(!(c>='a'&&c<='z')&&!(c>='A'&&c<='Z')&&!(c>='0'&&c<='9')&&c!='-'&&c!='_')return false;}return true;}
bool canonical(const uint8_t* p,size_t n,RioOtaManifest& m){
 const uint8_t magic[8]={'R','I','O','O','T','A','3',0};if(!p||n!=RIO_OTA_MANIFEST_BYTES||memcmp(p,magic,8))return false;
 m={};size_t num=0;while(num<32&&p[8+num])++num;if(!board_ok((const char*)p+8,num))return false;
 for(size_t i=num;i<32;i++)if(p[8+i])return false;memcpy(m.board,p+8,num);
 m.build=le32(p+40);m.image_bytes=le32(p+44);m.secure_version=le32(p+48);memcpy(m.image_sha256,p+52,32);
 for(size_t i=84;i<n;i++)if(p[i])return false;bool nonzero=false;for(auto c:m.image_sha256)nonzero|=c!=0;return m.build>0&&m.image_bytes>=4096&&nonzero;
}}
RioOtaResult rio_ota_accept(const uint8_t* m,size_t n,const uint8_t* sig,size_t sn,const RioOtaPolicy& p,RioOtaVerifier verify,void* ctx,bool confirm,bool battery_valid,uint8_t pct,RioOtaManifest& out){
 out={};if(!confirm)return RioOtaResult::NotAuthorized;if(!rio_ota_power_ready(battery_valid,pct,true))return RioOtaResult::BatteryLow;
 size_t bn=p.board?strnlen(p.board,33):0;if(!board_ok(p.board,bn)||!p.installed_build||!p.slot_bytes)return RioOtaResult::Unsupported;
 RioOtaManifest x{};if(!canonical(m,n,x))return RioOtaResult::InvalidManifest;if(strcmp(x.board,p.board))return RioOtaResult::WrongBoard;
 if(x.build<=p.installed_build||x.secure_version<p.installed_secure_version)return RioOtaResult::Rollback;
 if(x.image_bytes>p.slot_bytes||x.image_bytes>RIO_OTA_IMAGE_MAX)return RioOtaResult::TooLarge;
 if(!verify||!sig||sn<8||sn>RIO_OTA_SIG_MAX||!verify(ctx,m,n,sig,sn))return RioOtaResult::BadSignature;out=x;return RioOtaResult::Ready;
}
bool rio_ota_release_path(const RioOtaManifest& m,char* b,size_t cap){if(!b||!cap||!m.build||!board_ok(m.board,strnlen(m.board,sizeof m.board)))return false;int n=snprintf(b,cap,"/releases/%s/%lu/rios-esp32s3.bin",m.board,(unsigned long)m.build);return n>0&&(size_t)n<cap;}
bool rio_ota_digest_equal(const uint8_t a[32],const uint8_t b[32]){if(!a||!b)return false;unsigned d=0;for(size_t i=0;i<32;i++)d|=a[i]^b[i];return d==0;}

bool rio_ota_power_ready(bool valid,uint8_t pct,bool before_erase){
    return valid && pct<=100 && pct>=(before_erase?50:30);
}
RioOtaResult rio_ota_finalize(RioOtaResult stream_result,const RioOtaFinalizeOps& ops){
    if(!ops.abort_write)return RioOtaResult::Unsupported;
    if(stream_result!=RioOtaResult::Ready){
        ops.abort_write(ops.ctx);
        return stream_result==RioOtaResult::Cancelled||stream_result==RioOtaResult::FlashError||
               stream_result==RioOtaResult::TransportError||stream_result==RioOtaResult::ImageMismatch
            ?stream_result:RioOtaResult::ImageMismatch;
    }
    if(!ops.can_continue||!ops.seal||!ops.image_matches||!ops.select_boot){
        ops.abort_write(ops.ctx);return RioOtaResult::Unsupported;
    }
    if(!ops.can_continue(ops.ctx)){ops.abort_write(ops.ctx);return RioOtaResult::Cancelled;}
    // esp_ota_end consumes its handle even on failure. Do not abort a
    // consumed write handle, and never select a partition on partial success.
    if(!ops.seal(ops.ctx)||!ops.image_matches(ops.ctx))return RioOtaResult::ImageMismatch;
    if(!ops.can_continue(ops.ctx))return RioOtaResult::Cancelled;
    return ops.select_boot(ops.ctx)?RioOtaResult::RebootPending:RioOtaResult::FlashError;
}

RioOtaResult rio_ota_confirm_boot(bool pending,bool confirm,const RioOtaSelfTest& t,RioOtaBootAction mark,void* ctx){
    if(!pending)return RioOtaResult::Unsupported;
    if(!confirm)return RioOtaResult::NotAuthorized;
    if(!t.display_ok||!t.touch_or_keys_ok||!t.storage_ok||!t.rtc_ok||!t.network_ok||!t.ui_worker_ok)
        return RioOtaResult::HealthCheckPending;
    if(!mark)return RioOtaResult::Unsupported;
    return mark(ctx)?RioOtaResult::Ready:RioOtaResult::FlashError;
}
RioOtaResult rio_ota_revert_boot(bool pending,bool possible,bool confirm,RioOtaBootAction revert,void* ctx){
    if(!confirm)return RioOtaResult::NotAuthorized;
    if(!pending||!possible||!revert)return RioOtaResult::Unsupported;
    return revert(ctx)?RioOtaResult::RebootPending:RioOtaResult::FlashError;
}

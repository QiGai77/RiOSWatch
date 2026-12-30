#include "rio_ota.h"
#include <openssl/evp.h>
#include <openssl/ec.h>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>
bool verify(void* ctx,const uint8_t* msg,size_t n,const uint8_t* sig,size_t len){auto* m=EVP_MD_CTX_new();bool ok=EVP_DigestVerifyInit(m,nullptr,EVP_sha256(),nullptr,(EVP_PKEY*)ctx)==1&&EVP_DigestVerify(m,sig,len,msg,n)==1;EVP_MD_CTX_free(m);return ok;}
struct FinalizeFixture {
 std::vector<int> calls;
 bool before=true,after=true,seal=true,match=true,boot=true;
 unsigned checks=0;
 RioOtaFinalizeOps ops(){
  return {this,
   [](void* p){auto& f=*static_cast<FinalizeFixture*>(p); f.calls.push_back(1);return ++f.checks==1?f.before:f.after;},
   [](void* p){static_cast<FinalizeFixture*>(p)->calls.push_back(2);},
   [](void* p){auto& f=*static_cast<FinalizeFixture*>(p);f.calls.push_back(3);return f.seal;},
   [](void* p){auto& f=*static_cast<FinalizeFixture*>(p);f.calls.push_back(4);return f.match;},
   [](void* p){auto& f=*static_cast<FinalizeFixture*>(p);f.calls.push_back(5);return f.boot;}};
 }
};
void verify_commit_boundary(){
 using R=RioOtaResult;
 assert(!rio_ota_power_ready(false,90,true)&&!rio_ota_power_ready(true,101,false));
 assert(!rio_ota_power_ready(true,49,true)&&rio_ota_power_ready(true,50,true));
 assert(!rio_ota_power_ready(true,29,false)&&rio_ota_power_ready(true,30,false));
 auto check=[](FinalizeFixture f,R input,R want,std::vector<int> order){
  assert(rio_ota_finalize(input,f.ops())==want);assert(f.calls==order);
 };
 for(auto error:{R::TransportError,R::ImageMismatch,R::FlashError,R::Cancelled})
  check({},error,error,{2});
 FinalizeFixture f;f.before=false;check(f,R::Ready,R::Cancelled,{1,2});
 f={};f.seal=false;check(f,R::Ready,R::ImageMismatch,{1,3});
 f={};f.match=false;check(f,R::Ready,R::ImageMismatch,{1,3,4});
 f={};f.after=false;check(f,R::Ready,R::Cancelled,{1,3,4,1});
 f={};f.boot=false;check(f,R::Ready,R::FlashError,{1,3,4,1,5});
 check({},R::RebootPending,R::ImageMismatch,{2}); // no false success from a malformed stream status
 f={};auto incomplete=f.ops();incomplete.select_boot=nullptr;
 assert(rio_ota_finalize(R::Ready,incomplete)==R::Unsupported&&f.calls==std::vector<int>{2});
 check({},R::Ready,R::RebootPending,{1,3,4,1,5});
 puts("PASS OTA commit order: interrupted/corrupt stream, power gate, seal, metadata and final boot-selection failures");
}
void verify_boot_policy(){
 using R=RioOtaResult;
 struct Boot{unsigned calls=0;bool ok=true;} boot;
 auto action=[](void* p){auto& b=*static_cast<Boot*>(p);++b.calls;return b.ok;};
 const RioOtaSelfTest good{true,true,true,true,true,true};
 assert(rio_ota_confirm_boot(false,true,good,action,&boot)==R::Unsupported);
 assert(rio_ota_confirm_boot(true,false,good,action,&boot)==R::NotAuthorized);
 for(bool RioOtaSelfTest::*bit:{&RioOtaSelfTest::display_ok,&RioOtaSelfTest::touch_or_keys_ok,
     &RioOtaSelfTest::storage_ok,&RioOtaSelfTest::rtc_ok,&RioOtaSelfTest::network_ok,&RioOtaSelfTest::ui_worker_ok}){
  auto bad=good;bad.*bit=false;
  assert(rio_ota_confirm_boot(true,true,bad,action,&boot)==R::HealthCheckPending);
 }
 assert(boot.calls==0);
 assert(rio_ota_confirm_boot(true,true,good,action,&boot)==R::Ready&&boot.calls==1);
 boot.ok=false;assert(rio_ota_confirm_boot(true,true,good,action,&boot)==R::FlashError&&boot.calls==2);
 assert(rio_ota_revert_boot(true,true,false,action,&boot)==R::NotAuthorized);
 assert(rio_ota_revert_boot(false,true,true,action,&boot)==R::Unsupported);
 assert(rio_ota_revert_boot(true,false,true,action,&boot)==R::Unsupported&&boot.calls==2);
 assert(rio_ota_revert_boot(true,true,true,action,&boot)==R::FlashError&&boot.calls==3);
 boot.ok=true;assert(rio_ota_revert_boot(true,true,true,action,&boot)==R::RebootPending&&boot.calls==4);
 puts("PASS OTA boot policy: local consent and all six health checks required; rollback requires pending and a valid fallback");
}
int main(int argc,char** argv){
 verify_commit_boundary();verify_boot_policy();
 auto* g=EVP_PKEY_CTX_new_id(EVP_PKEY_EC,nullptr);assert(g&&EVP_PKEY_keygen_init(g)==1&&EVP_PKEY_CTX_set_ec_paramgen_curve_nid(g,NID_X9_62_prime256v1)==1);EVP_PKEY* k=nullptr;assert(EVP_PKEY_keygen(g,&k)==1);EVP_PKEY_CTX_free(g);
 uint8_t m[96]{};
 assert(argc==2);
 auto* input=std::fopen(argv[1],"rb");
 assert(input && std::fread(m,1,sizeof m,input)==sizeof m);
 assert(std::fgetc(input)==EOF);
 std::fclose(input);
 auto* c=EVP_MD_CTX_new();size_t sn=0;assert(EVP_DigestSignInit(c,nullptr,EVP_sha256(),nullptr,k)==1&&EVP_DigestSign(c,nullptr,&sn,m,sizeof m)==1);std::vector<uint8_t> sig(sn);assert(EVP_DigestSign(c,sig.data(),&sn,m,sizeof m)==1);EVP_MD_CTX_free(c);
 RioOtaPolicy p{"RIO-S3-TEST",100,2,4194304};RioOtaManifest out{};
 auto check=[&](bool yes=true,bool bv=true,uint8_t batt=60){return rio_ota_accept(m,sizeof m,sig.data(),sn,p,verify,k,yes,bv,batt,out);};
 assert(check()==RioOtaResult::Ready);char path[100];assert(rio_ota_release_path(out,path,sizeof path)&&strcmp(path,"/releases/RIO-S3-TEST/101/rios-esp32s3.bin")==0);
 assert(check(false)==RioOtaResult::NotAuthorized);assert(check(true,false)==RioOtaResult::BatteryLow);assert(check(true,true,49)==RioOtaResult::BatteryLow);
 p.board="OTHER";assert(check()==RioOtaResult::WrongBoard);p.board="RIO-S3-TEST";p.installed_build=101;assert(check()==RioOtaResult::Rollback);p.installed_build=100;p.slot_bytes=2000000;assert(check()==RioOtaResult::TooLarge);p.slot_bytes=4194304;
 m[52]^=2;assert(check()==RioOtaResult::BadSignature);m[52]^=2;m[95]=1;assert(check()==RioOtaResult::InvalidManifest);m[95]=0;assert(check()==RioOtaResult::Ready);sig[0]^=1;assert(check()==RioOtaResult::BadSignature);
 EVP_PKEY_free(k);puts("PASS OTA policy: actual ephemeral P256 signature/verification, no trust-on-first-use; tampering, board/build/size/power/owner gates");
}

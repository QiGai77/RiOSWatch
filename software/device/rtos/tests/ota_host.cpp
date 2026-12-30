#include "rio_ota.h"
#include <openssl/evp.h>
#include <openssl/ec.h>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>
bool verify(void* ctx,const uint8_t* msg,size_t n,const uint8_t* sig,size_t len){auto* m=EVP_MD_CTX_new();bool ok=EVP_DigestVerifyInit(m,nullptr,EVP_sha256(),nullptr,(EVP_PKEY*)ctx)==1&&EVP_DigestVerify(m,sig,len,msg,n)==1;EVP_MD_CTX_free(m);return ok;}
int main(int argc,char** argv){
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

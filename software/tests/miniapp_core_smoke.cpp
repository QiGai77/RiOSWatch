#include "rio_miniapp_core.h"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/sha.h>
#include <cassert>
#include <vector>
#include <fstream>
#include <iostream>
#include <cstring>
struct Store {EVP_PKEY* key=nullptr;std::vector<uint8_t> bytes;bool fail=false;};
bool h(void*,const uint8_t* p,size_t n,uint8_t* out){return SHA256(p,n,out)!=nullptr;}
bool v(void* c,const uint8_t d[32],const uint8_t* s,size_t n){auto*k=((Store*)c)->key;auto* x=EVP_PKEY_CTX_new(k,nullptr);bool ok=x&&EVP_PKEY_verify_init(x)>0&&EVP_PKEY_CTX_set_signature_md(x,EVP_sha256())>0&&EVP_PKEY_verify(x,s,n,d,32)==1;EVP_PKEY_CTX_free(x);return ok;}
bool load(void*c,uint8_t* p,size_t cap,size_t*n){auto& b=((Store*)c)->bytes;if(b.size()>cap)return false;if(!b.empty())memcpy(p,b.data(),b.size());*n=b.size();return true;}
bool save(void*c,const uint8_t* p,size_t n){auto&s=*(Store*)c;if(s.fail)return false;s.bytes.assign(p,p+n);return true;}
std::vector<uint8_t> file(const char* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char**argv){
 assert(argc==6);Store s{};FILE*f=fopen(argv[1],"rb");assert(f);s.key=PEM_read_PUBKEY(f,nullptr,nullptr,nullptr);fclose(f);assert(s.key);
 auto a=file(argv[2]),b=file(argv[3]),invalid=file(argv[4]),foreign=file(argv[5]);RioMiniConfig cfg{&s,h,v,load,save};RioMiniRegistry r;
 assert(r.configure(cfg));assert(r.count()==0);assert(r.stage(a.data(),a.size()));assert(r.count()==0&&s.bytes.empty());
 auto tamper=a;tamper[20]^=1;assert(!r.stage(tamper.data(),tamper.size()));assert(!r.stage(invalid.data(),invalid.size()));assert(!r.stage(foreign.data(),foreign.size()));
 assert(r.stage(a.data(),a.size()));s.fail=true;assert(!r.install()&&r.count()==0);s.fail=false;assert(r.install()&&r.count()==1);assert(r.at(0)->state==0);
 assert(r.set_counter(0,5));s.fail=true;assert(!r.set_counter(0,6)&&r.at(0)->state==5);assert(!r.remove(0)&&r.count()==1);s.fail=false;
 RioMiniRegistry restored;assert(restored.configure(cfg)&&restored.count()==1&&restored.at(0)->state==5);
 assert(restored.stage(b.data(),b.size())&&restored.install()&&restored.count()==2);
 assert(!restored.set_counter(1,1));assert(restored.remove(0)&&restored.count()==1);
 RioMiniRegistry again;assert(again.configure(cfg)&&again.count()==1&&!strcmp(again.at(0)->manifest.id,"studio.card"));
 s.bytes[9]^=1;RioMiniRegistry corrupt;assert(!corrupt.configure(cfg)&&!corrupt.ready()&&corrupt.count()==0);
 EVP_PKEY_free(s.key);std::cout<<"miniapps actual ECDSA, confirmation boundary, atomic failure/restart and tamper checks PASS\n";
}

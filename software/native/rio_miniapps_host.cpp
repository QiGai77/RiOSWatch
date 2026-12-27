#include "rio_miniapps_host.h"
#include "rio_miniapps.h"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/core_names.h>
#include <openssl/sha.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>
#include <vector>
#include <filesystem>
namespace {
bool read_bounded(const std::string& path,uint8_t* dst,size_t cap,size_t* n,bool missing=false){
 int fd=open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_NONBLOCK);
 if(fd<0){if(missing&&errno==ENOENT){*n=0;return true;}return false;}
 struct stat st{};bool ok=fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_size>=0&&uint64_t(st.st_size)<=cap;
 size_t pos=0;if(ok){while(pos<size_t(st.st_size)){ssize_t got=read(fd,dst+pos,size_t(st.st_size)-pos);if(got<=0){ok=false;break;}pos+=got;}uint8_t extra;if(ok&&read(fd,&extra,1)!=0)ok=false;}
 close(fd);if(ok)*n=pos;return ok;
}
}
struct RioMiniHost::Impl {
 EVP_PKEY* key=nullptr;std::filesystem::path store;bool ready=false;
 ~Impl(){EVP_PKEY_free(key);}
 static bool hash(void*,const uint8_t* p,size_t n,uint8_t out[32]){return SHA256(p,n,out)!=nullptr;}
 static bool verify(void* c,const uint8_t digest[32],const uint8_t* der,size_t n){
  auto*self=(Impl*)c;EVP_PKEY_CTX* ctx=EVP_PKEY_CTX_new(self->key,nullptr);
  bool ok=ctx&&EVP_PKEY_verify_init(ctx)>0&&EVP_PKEY_CTX_set_signature_md(ctx,EVP_sha256())>0&&EVP_PKEY_verify(ctx,der,n,digest,32)==1;EVP_PKEY_CTX_free(ctx);return ok;
 }
 static bool load(void* c,uint8_t* p,size_t n,size_t* read){return read_bounded(((Impl*)c)->store.string(),p,n,read,true);}
 static bool save(void* c,const uint8_t* p,size_t n){
  auto*self=(Impl*)c;auto dir=self->store.parent_path();if(dir.empty())dir=".";
  std::string tmp=(dir/".rio-miniapps-XXXXXX").string();std::vector<char> path(tmp.begin(),tmp.end());path.push_back(0);
  int fd=mkstemp(path.data());if(fd<0)return false;bool ok=fchmod(fd,0600)==0;size_t at=0;
  while(ok&&at<n){ssize_t wrote=write(fd,p+at,n-at);if(wrote<=0)ok=false;else at+=wrote;}
  if(ok)ok=fsync(fd)==0;if(close(fd))ok=false;if(ok)ok=rename(path.data(),self->store.c_str())==0;
  if(!ok){unlink(path.data());return false;}int dfd=open(dir.c_str(),O_RDONLY|O_DIRECTORY);if(dfd>=0){(void)fsync(dfd);close(dfd);}return true;
 }
};
RioMiniHost::RioMiniHost(std::string path,std::string store):impl(new Impl){
 uint8_t pem[4096];size_t n=0;if(store.empty()||!read_bounded(path,pem,sizeof pem,&n)||!n)return;
 BIO* b=BIO_new_mem_buf(pem,int(n));impl->key=PEM_read_bio_PUBKEY(b,nullptr,nullptr,nullptr);BIO_free(b);
 char group[64]{};size_t length=0;
 if(!impl->key||!EVP_PKEY_is_a(impl->key,"EC")||!EVP_PKEY_get_utf8_string_param(impl->key,OSSL_PKEY_PARAM_GROUP_NAME,group,sizeof(group),&length)||strcmp(group,"prime256v1"))return;
 impl->store=std::move(store);RioMiniConfig c{impl.get(),Impl::hash,Impl::verify,Impl::load,Impl::save};impl->ready=rio_miniapps_configure(c);
}
RioMiniHost::~RioMiniHost(){if(impl&&impl->ready)rio_miniapps_reset();}
bool RioMiniHost::valid()const{return impl->ready;}
bool RioMiniHost::offer(const std::string& path){uint8_t raw[RIO_MINI_PACKAGE_MAX];size_t n=0;return valid()&&read_bounded(path,raw,sizeof raw,&n)&&rio_miniapps_offer(raw,n);}

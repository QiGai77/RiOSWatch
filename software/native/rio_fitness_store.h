#pragma once
/* Explicit owner-selected host file. No default path or network upload. */
#include "rio_app.h"
#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>
namespace rio_host_time {
class FitnessStore{
 std::string path;uint32_t saved=0;bool enabled=false,existing=false;struct stat observed{};
 [[noreturn]] void fail(const char* why){rio_app_fitness_storage_status(false,true);enabled=false;throw std::runtime_error(why);}
 bool inspect(struct stat& st){if(lstat(path.c_str(),&st)==0){if(!S_ISREG(st.st_mode)||st.st_nlink!=1)fail("fitness storage must be an ordinary single-link file");return true;}if(errno!=ENOENT)fail("fitness path unavailable");return false;}
 static bool same(const struct stat&a,const struct stat&b){return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec;}
public:
 explicit FitnessStore(std::string p):path(std::move(p)){}
 void load(){
  if(path.empty())return;if(rio_app_model()->demo)fail("fitness records disabled in demo mode");
  existing=inspect(observed);if(existing){
    int fd=open(path.c_str(),O_RDONLY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)fail("fitness file unreadable");struct stat actual{};
    if(fstat(fd,&actual)||!same(observed,actual)||actual.st_size!=RIO_FITNESS_RECORD_BYTES){close(fd);fail("invalid fitness file (left unchanged)");}
    std::array<uint8_t,RIO_FITNESS_RECORD_BYTES>b{};size_t off=0;while(off<b.size()){ssize_t n=read(fd,b.data()+off,b.size()-off);if(n<0&&errno==EINTR)continue;if(n<=0){close(fd);fail("fitness read failed");}off+=size_t(n);}close(fd);
    if(!rio_app_fitness_restore(b.data(),b.size()))fail("invalid fitness record (left unchanged)");
  }
  saved=rio_app_fitness_revision();enabled=true;rio_app_fitness_storage_status(true,false);
 }
 void sync(){
  if(!enabled||saved==rio_app_fitness_revision())return;
  struct stat st{};bool now=inspect(st);if(now!=existing||(now&&!same(observed,st)))fail("fitness file changed externally (left unchanged)");
  std::array<uint8_t,RIO_FITNESS_RECORD_BYTES>b{};uint32_t rev=0;if(!rio_app_fitness_encode(b.data(),b.size(),&rev))fail("fitness record encoding rejected");
  std::string tmp=path+".tmp.XXXXXX";int fd=mkstemp(tmp.data());if(fd<0)fail("fitness temporary file unavailable");
  size_t off=0;bool ok=true;while(off<b.size()){ssize_t n=write(fd,b.data()+off,b.size()-off);if(n<0&&errno==EINTR)continue;if(n<=0){ok=false;break;}off+=size_t(n);}if(ok&&fsync(fd))ok=false;if(close(fd))ok=false;
  if(!ok){unlink(tmp.c_str());fail("fitness file write failed");}
  struct stat check{};int check_result=lstat(path.c_str(),&check);bool found=check_result==0;
  if((check_result&&errno!=ENOENT)||found!=existing||(found&&(!S_ISREG(check.st_mode)||check.st_nlink!=1||!same(observed,check)))){unlink(tmp.c_str());fail("fitness file changed externally");}
  if(existing){if(rename(tmp.c_str(),path.c_str())){unlink(tmp.c_str());fail("fitness atomic rename failed");}}
  else {if(link(tmp.c_str(),path.c_str())){unlink(tmp.c_str());fail("fitness new-file creation failed");}unlink(tmp.c_str());}
  existing=inspect(observed);if(!existing)fail("fitness file disappeared");saved=rev;rio_app_fitness_storage_status(true,false);
 }
};
}

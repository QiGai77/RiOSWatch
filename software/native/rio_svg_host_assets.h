// Host-only asset loading. Prefer the approved SVG skin whenever its pack exists.
#pragma once
#include "rio_svg_bridge.h"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <filesystem>
namespace rio_host_assets {
class Pack{
 FILE* f=nullptr;
 static bool read(uint32_t offset,uint8_t*dst,size_t n,void*ctx){
   auto*f=static_cast<FILE*>(ctx);return std::fseek(f,offset,SEEK_SET)==0&&std::fread(dst,1,n,f)==n;
 }
public:
 Pack()=default;Pack(const Pack&)=delete;Pack&operator=(const Pack&)=delete;
 ~Pack(){rio_svg_bridge::configure(nullptr,nullptr);if(f)std::fclose(f);}
 bool open(std::string path,bool legacy=false){
   if(legacy&&!path.empty())throw std::runtime_error("Choose --svg-assets or --legacy-ui");
   if(legacy)return false;
   if(path.empty()){
     const char* old=std::getenv("RIO_LEGACY_UI");
     if(old&&std::string(old)=="1")return false; // explicit legacy regression mode
     const char* candidates[]={
       "rio_svg_assets.bin","assets/svg_design/rio_svg_assets.bin","software/assets/svg_design/rio_svg_assets.bin",
#ifdef RIO_SVG_DEFAULT_PATH
       RIO_SVG_DEFAULT_PATH,
#endif
     };
     for(auto*p:candidates){std::error_code ec;if(std::filesystem::is_regular_file(p,ec)){path=p;break;}}
     if(path.empty()){std::fprintf(stderr,"RiOS: SVG pack missing; using offline-compatible legacy skin. Supply --svg-assets.\n");return false;}
   }
#ifdef _WIN32
   f=_wfopen(std::filesystem::u8path(path).c_str(),L"rb");
#else
   f=std::fopen(path.c_str(),"rb");
#endif
   if(!f)throw std::runtime_error("SVG asset pack unavailable");
   const auto&a=rio_svg_native::assets[rio_svg_native::asset_count-1];
   const size_t expected=size_t(a.offset)+a.compressed_size;
   if(std::fseek(f,0,SEEK_END)||std::ftell(f)<0||size_t(std::ftell(f))!=expected||std::fseek(f,0,SEEK_SET))
     throw std::runtime_error("SVG asset pack size mismatch");
   rio_svg_bridge::configure(read,f);return true;
 }
};
}

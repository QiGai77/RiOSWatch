#pragma once
#include <cstdlib>
constexpr unsigned MALLOC_CAP_8BIT=1,MALLOC_CAP_SPIRAM=2;
inline void* heap_caps_malloc(size_t bytes,unsigned){return malloc(bytes);}
inline void* heap_caps_calloc(size_t n,size_t bytes,unsigned){return calloc(n,bytes);}
inline void heap_caps_free(void* p){free(p);}

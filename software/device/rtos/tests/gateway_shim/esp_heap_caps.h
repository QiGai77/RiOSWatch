#pragma once
#include <cstdlib>
#include <atomic>
constexpr unsigned MALLOC_CAP_8BIT=1,MALLOC_CAP_SPIRAM=2;
inline std::atomic<size_t> fixture_heap_fail_size{0},fixture_heap_watch_size{0},fixture_heap_fail_calloc_size{0};
inline std::atomic<void*> fixture_heap_watched{nullptr};
inline std::atomic<bool> fixture_heap_fail_preview{false};
inline std::atomic<unsigned> fixture_heap_malloc_failures{0},fixture_heap_calloc_failures{0};
inline void* heap_caps_malloc(size_t bytes,unsigned){
 if(bytes==fixture_heap_fail_size.load()||(fixture_heap_fail_preview&&bytes>=51200&&bytes<52000)){++fixture_heap_malloc_failures;return nullptr;}
 void* p=malloc(bytes);if(p&&bytes==fixture_heap_watch_size.load())fixture_heap_watched.store(p);return p;
}
inline void* heap_caps_calloc(size_t n,size_t bytes,unsigned){if(n*bytes==fixture_heap_fail_calloc_size.load()){++fixture_heap_calloc_failures;return nullptr;}return calloc(n,bytes);}
inline void heap_caps_free(void* p){if(p&&p==fixture_heap_watched.load())fixture_heap_watched.store(nullptr);free(p);}

#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string>
#include <cstring>
#include <chrono>
#include <type_traits>
class String {
 std::string value;
public:
 String()=default;String(const char* s):value(s?s:""){}String(std::string s):value(std::move(s)){}
 template<class I,typename std::enable_if<std::is_integral<I>::value,int>::type=0> String(I n):value(std::to_string(n)){}
 const char* c_str()const{return value.c_str();}
 bool startsWith(const char* s)const{return value.rfind(s,0)==0;}
 bool operator!=(const char* s)const{return value!=s;}
 friend String operator+(const String& a,const String& b){return String(a.value+b.value);}
};
class Stream {
public:
 virtual ~Stream()=default;virtual size_t write(uint8_t)=0;virtual size_t write(const uint8_t*,size_t)=0;
 virtual int available()=0;virtual int read()=0;virtual int peek()=0;virtual void flush()=0;
};
inline uint32_t esp_random(){return 0x1234abcd;}
inline uint32_t millis(){static const auto start=std::chrono::steady_clock::now();return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count();}

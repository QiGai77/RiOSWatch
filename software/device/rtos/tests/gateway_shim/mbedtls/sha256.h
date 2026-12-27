#pragma once
#include <openssl/sha.h>
inline int mbedtls_sha256(const unsigned char* data,size_t n,unsigned char out[32],int sha224){return sha224||!SHA256(data,n,out)?1:0;}

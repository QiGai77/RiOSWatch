#pragma once
#include <stdbool.h>
#include <string.h>
#define RIO_CONNECTOR_COUNT 5
typedef enum {RIO_CONNECTOR_UNKNOWN=0,RIO_CONNECTOR_UNAVAILABLE,RIO_CONNECTOR_NOT_CONFIGURED,RIO_CONNECTOR_UNVERIFIED,RIO_CONNECTOR_VERIFIED,RIO_CONNECTOR_REAUTHORIZE} RioConnectorStatus;
static inline const char* rio_connector_key(unsigned i){
    const char* names[]={"github","gmail","calendar","drive","mcp"};
    return i<RIO_CONNECTOR_COUNT?names[i]:"";
}
static inline bool rio_connector_parse(const char* value,RioConnectorStatus* out){
    if(!value||!out)return false;
    const char* names[]={"unknown","unavailable","not_configured","unverified","verified","reauthorize_required"};
    for(unsigned i=1;i<6;++i){if(!strcmp(value,names[i])){*out=(RioConnectorStatus)i;return true;}}
    return false;
}

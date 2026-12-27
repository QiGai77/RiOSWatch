#include "rio_esp_fitness_store.h"
#include "rio_fitness.h"
#include <nvs.h>
#include <nvs_flash.h>
RioPrefsLoad rio_esp_fitness_load(void*,uint8_t* b,size_t n){
 if(!b||n!=RIO_FITNESS_RECORD_BYTES)return RioPrefsLoad::Invalid;
 if(nvs_flash_init_partition("fitness")!=ESP_OK)return RioPrefsLoad::IoError;
 nvs_handle_t h;esp_err_t e=nvs_open_from_partition("fitness","rios_fitness",NVS_READONLY,&h);
 if(e==ESP_ERR_NVS_NOT_FOUND)return RioPrefsLoad::Missing;if(e!=ESP_OK)return RioPrefsLoad::IoError;
 size_t size=0;e=nvs_get_blob(h,"history",nullptr,&size);if(e==ESP_ERR_NVS_NOT_FOUND){nvs_close(h);return RioPrefsLoad::Missing;}
 if(e!=ESP_OK){nvs_close(h);return RioPrefsLoad::IoError;}if(size!=n){nvs_close(h);return RioPrefsLoad::Invalid;}
 e=nvs_get_blob(h,"history",b,&size);nvs_close(h);if(e!=ESP_OK)return RioPrefsLoad::IoError;
 return rio_fitness::valid_record(b,size)?RioPrefsLoad::Read:RioPrefsLoad::Invalid;
}
bool rio_esp_fitness_save(void*,const uint8_t* b,size_t n){
 if(n!=RIO_FITNESS_RECORD_BYTES||!rio_fitness::valid_record(b,n))return false;nvs_handle_t h;
 if(nvs_open_from_partition("fitness","rios_fitness",NVS_READWRITE,&h)!=ESP_OK)return false;
 bool ok=nvs_set_blob(h,"history",b,n)==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);return ok;
}

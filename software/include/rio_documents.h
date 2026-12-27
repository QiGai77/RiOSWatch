#pragma once
#include "lvgl.h"
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
#define RIO_DOC_ROWS 4
typedef enum {RIO_DOC_NONE,RIO_DOC_ROOT,RIO_DOC_LIST,RIO_DOC_OPEN,RIO_DOC_MANIFEST,RIO_DOC_PAGE,RIO_DOC_SUMMARY} RioDocOp;
typedef enum {RIO_DOC_DIR,RIO_DOC_PDF,RIO_DOC_WORD,RIO_DOC_SLIDES,RIO_DOC_SHEET,RIO_DOC_IMAGE,RIO_DOC_CODE,RIO_DOC_TEXT,RIO_DOC_OTHER} RioDocKind;
typedef struct {uint32_t epoch,nonce,task,attachment;RioDocOp op;bool resource;char node[33];uint16_t page,size;uint8_t zoom,x,y;} RioDocRequest;
typedef struct {char id[33],name[96];RioDocKind kind;uint32_t size;bool previewable;} RioDocEntry;
typedef struct {char id[33],parent[33];uint16_t page,pages,total;uint8_t count;RioDocEntry entries[RIO_DOC_ROWS];} RioDocList;
typedef struct {uint32_t task,attachment;uint16_t pages;RioDocKind kind;char name[96],sha256[65];} RioDocManifest;
typedef struct {uint32_t task,attachment;uint16_t pages;RioDocKind kind;char sha256[65],snippet[961];bool handoff_recommended;} RioDocSummary;
typedef struct {uint32_t remote_epoch,task,attachment;uint16_t page,pages,width,height;uint8_t zoom,x,y;uint32_t bytes;bool sha_verified;} RioDocFrame;
typedef void (*RioDocDispatch)(uint32_t nonce,void* ctx);
typedef void (*RioDocBack)(void* ctx);
// UI owner only. Adapter copies pending request synchronously then queues network work.
void rio_documents_enter(uint32_t local_epoch,RioDocDispatch dispatch,RioDocBack back,void* ctx);
void rio_documents_enter_attachment(uint32_t local_epoch,uint32_t task,uint32_t attachment,RioDocDispatch dispatch,RioDocBack back,void* ctx);
void rio_documents_close(void);
void rio_documents_tick(uint32_t elapsed_ms);
bool rio_documents_pending(uint32_t local_epoch,uint32_t nonce,RioDocRequest* out);
bool rio_documents_root_result(const RioDocRequest*,const char* root);
bool rio_documents_list_result(const RioDocRequest*,const RioDocList*);
bool rio_documents_manifest_result(const RioDocRequest*,const RioDocManifest*);
bool rio_documents_summary_result(const RioDocRequest*,const RioDocSummary*);
bool rio_documents_frame_result(const RioDocRequest*,const RioDocFrame*,const uint8_t* bytes);
bool rio_documents_error(const RioDocRequest*,const char* safe_status);
bool rio_documents_back(void); // true if internal back consumed
bool rio_documents_turn(int delta);
lv_obj_t* rio_documents_create(lv_obj_t* parent);
void rio_documents_refresh(lv_obj_t* root);
typedef struct {bool active,ready,waiting,document;uint16_t page,pages;uint32_t task,attachment;bool resource;bool fullscreen;uint16_t viewport;uint8_t zoom;bool summary,summary_ready;} RioDocStatus;
RioDocStatus rio_documents_status(void);
// UI-driven commands (tests use actual LVGL clicks, not these shortcuts).
#ifdef __cplusplus
}
#endif

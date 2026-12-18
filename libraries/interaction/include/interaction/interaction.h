#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define IA_VERSION 1u
typedef struct ia_session ia_session;
typedef enum { IA_OK, IA_INVALID, IA_BUSY, IA_STALE, IA_ERROR } ia_status;
typedef enum {
    IA_RUN_STARTED,
    IA_DELTA,
    IA_COMMITTED,
    IA_IMAGE,
    IA_AUDIO,
    IA_TOOL_STARTED,
    IA_TOOL_COMPLETED,
    IA_RUN_COMPLETED,
    IA_RUN_FAILED,
    IA_CANCELLED,
    IA_CAPTURE_STARTED,
    IA_CAPTURE_STOPPED,
    IA_SPEECH_STARTED,
    IA_SPEECH_STOPPED,
    IA_PREVIEW,
    IA_TRANSCRIPT,
    IA_SYNTHESIS,
    IA_PLAYING,
    IA_STOPPED,
    IA_DRAINED,
    IA_FAILURE
} ia_event;
// UTF-8 or binary callback views expire on return. Serialize calls on one host thread.
typedef struct {
    uint32_t version;
    void* user;
    void (*event)(void*, int kind, uint64_t operation, const void*, size_t);
    void (*request)(void*, uint64_t operation, const char* text, size_t);
    void (*cancel)(void*, uint64_t operation);
} ia_callbacks;
uint32_t ia_version(void);
ia_status ia_open(const ia_callbacks*, ia_session**);
ia_status ia_submit(ia_session*, const char*, size_t);
ia_status ia_delta(ia_session*, uint64_t operation, uint64_t sequence, const char*, size_t, int committed);
ia_status ia_finish(ia_session*, uint64_t operation);
ia_status ia_cancel(ia_session*);
ia_status ia_last_answer(ia_session*, char** utf8, size_t* length);
void ia_free(void*);
// Close outside callbacks after detaching asynchronous producers. Consumes the handle.
ia_status ia_close(ia_session**);
#ifdef __cplusplus
}
#endif

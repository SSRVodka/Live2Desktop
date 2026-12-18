#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define IA_VERSION 1u
#define IA_INPUT_IMAGE 1u
#define IA_INPUT_AUDIO 2u
#define IA_OUTPUT_AUDIO 4u
typedef struct {
    int kind; /* IA_IMAGE or IA_AUDIO */
    const void* data;
    size_t length;
    uint64_t sequence, timestamp_us;
    const char* format;
} ia_frame;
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
    IA_FAILURE,
    IA_OVERFLOW,
    IA_APPROVAL_REQUESTED,
    IA_ACTION_STARTED,
    IA_ACTION_COMPLETED,
    IA_ACTION_CANCELLED,
    IA_ACTION_FAILED,
    IA_COMPACTING,
    IA_COMPACTED,
    IA_SKILL_ACTIVATED,
    IA_SKILL_DEACTIVATED,
    IA_TOOL_FAILED
} ia_event;
// UTF-8 or binary callback views expire on return. Serialize calls on one host thread.
typedef struct {
    uint32_t version;
    void* user;
    void (*event)(void*, int kind, uint64_t operation, const void*, size_t);
    void (*request)(void*, uint64_t operation, const char* text, size_t);
    void (*cancel)(void*, uint64_t operation);
    uint32_t capabilities;
    void (*input)(void*, uint64_t operation, const ia_frame*);
} ia_callbacks;
typedef enum { IA_LOG_OFF, IA_LOG_ERROR, IA_LOG_WARN, IA_LOG_INFO, IA_LOG_DEBUG } ia_log_level;
// The line contains metadata only and expires when the callback returns.
typedef void (*ia_log_sink)(void* user, int level, const char* line);
uint32_t ia_version(void);
typedef struct ia_agent ia_agent;
typedef struct ia_subscription ia_subscription;
typedef struct ia_edit ia_edit;
typedef enum { IA_BEFORE, IA_POLICY, IA_AFTER, IA_ON } ia_phase;
typedef enum { IA_ALLOW, IA_DENY, IA_REQUIRE_APPROVAL } ia_decision;
typedef enum { IA_COMPLETED, IA_DENIED, IA_FAILED, IA_ABORTED } ia_outcome;
#define IA_ALL_EVENTS UINT32_MAX
typedef struct {
    uint32_t size, version, phase, kind;
    uint64_t operation, sequence, run;
    const char *session, *name, *payload;
    size_t length;
    uint32_t outcome;
    int64_t timestamp_us;
    uint64_t parent; /* Scheduling operation for a physical action, otherwise zero. */
} ia_view;
/* Views and optional edit handles expire on return. Callbacks run on workers.
   Hooks can use ia_unsubscribe and ia_post. Serialize other commands on the owner. */
typedef uint32_t (*ia_hook_fn)(void*, const ia_view*, ia_edit*);
typedef struct {
    uint32_t size, version, phase, kind;
    const char* name;
    ia_hook_fn callback;
    void* user;
} ia_hook;
ia_status ia_create(ia_agent**);
void ia_release(ia_agent**);
ia_status ia_open_session(ia_agent*, const char* id, const ia_callbacks*, ia_session**);
/* Provide exactly one scope. Empty name matches all operations. */
ia_status ia_subscribe(ia_agent*, ia_session*, const ia_hook*, ia_subscription**);
void ia_unsubscribe(ia_subscription**);
ia_status ia_replace_arguments(ia_edit*, const char*, size_t);
ia_status ia_invoke(ia_session*, const char* name, const char* arguments, uint64_t* id);
ia_status ia_approve(ia_session*, uint64_t id, int allow);
ia_status ia_cancel_operation(ia_session*, uint64_t id);
/* Queued commands execute on the next owner poll. Closing discards pending commands. */
typedef void (*ia_command)(void*, ia_session*);
ia_status ia_post(ia_session*, ia_command, void* user);
ia_status ia_poll(ia_session*);
ia_status ia_drain(ia_session*);
ia_status ia_open(const ia_callbacks*, ia_session**);
// Set outside callbacks. IA_LOG_OFF detaches the previous sink.
ia_status ia_set_event_log(ia_session*, int threshold, ia_log_sink, void* user);
ia_status ia_submit(ia_session*, const char*, size_t);
ia_status ia_submit_frame(ia_session*, const char* text, size_t length, const ia_frame*);
ia_status ia_output(ia_session*, uint64_t operation, const ia_frame*);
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

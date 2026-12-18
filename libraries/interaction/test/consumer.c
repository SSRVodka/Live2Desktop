#include "interaction/interaction.h"
#include <string.h>
#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr))                                                                                         \
            return __LINE__;                                                                                 \
    } while (0)
static uint64_t current;
static int events, images;
static void log_event(void* user, int level, const char* line) {
    if (level == IA_LOG_INFO && strstr(line, "event=RunStarted ") && !strstr(line, "Hi"))
        ++*(int*)user;
}
static void input(void* user, uint64_t id, const ia_frame* f) {
    if (f->kind == IA_IMAGE && f->length == 3 && !memcmp(f->data, "a\0b", 3))
        images++;
}
static void observe(void* u, int kind, uint64_t id, const void* data, size_t n) {
    ++events;
    if (kind == IA_IMAGE && n == sizeof(ia_frame))
        input(u, id, data);
}
static void request(void* u, uint64_t op, const char* text, size_t length) { current = op; }
int main(void) {
    ia_callbacks cb = {0, NULL, observe, request, NULL};
    ia_session* s = NULL;
    CHECK(ia_open(&cb, &s) == IA_INVALID);
    cb.version = ia_version();
    cb.input = input;
    cb.capabilities = IA_INPUT_IMAGE;
    CHECK(cb.version == IA_VERSION && ia_open(&cb, &s) == IA_OK);
    int starts = 0;
    CHECK(ia_set_event_log(s, IA_LOG_INFO, NULL, NULL) == IA_INVALID);
    CHECK(ia_set_event_log(s, IA_LOG_INFO, log_event, &starts) == IA_OK);
    CHECK(ia_submit(s, "Hi", 2) == IA_OK && current && starts == 1);
    CHECK(ia_set_event_log(s, IA_LOG_OFF, NULL, NULL) == IA_OK);
    CHECK(ia_submit(s, "Hi", 2) == IA_BUSY);
    CHECK(ia_delta(s, current, 0, "Hello", 5, 1) == IA_OK);
    CHECK(ia_finish(s, current) == IA_OK && ia_finish(s, current) == IA_STALE);
    char* answer = NULL;
    size_t len = 0;
    CHECK(ia_last_answer(s, &answer, &len) == IA_OK);
    ia_frame image = {IA_IMAGE, "a\0b", 3, 0, 0, "image/png"};
    CHECK(ia_submit_frame(s, "picture", 7, &image) == IA_OK && images == 1);
    CHECK(ia_output(s, current, &image) == IA_OK && images == 2 && starts == 1);
    CHECK(ia_cancel(s) == IA_OK && ia_output(s, current, &image) == IA_STALE);
    CHECK(ia_close(&s) == IA_OK && !s && len == 5 && !strcmp(answer, "Hello"));
    ia_free(answer);
    int count = events;
    CHECK(ia_cancel(s) == IA_INVALID && count == events && events >= 4);
    return 0;
}

#include "agent/agent.h"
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
static void request(void* u, uint64_t op, const char* text, size_t length) {
    current = op;
}
static int deltas, outcomes, unknown, posted;
static ia_subscription* once;
static char retained[5];
static uint64_t last;
static void command(void* user, ia_session* s) {
    if (s == user)
        ++posted;
}
static uint32_t copy_delta(void* user, const ia_view* v, ia_edit* edit) {
    ia_session* s = user;
    if (v->length == sizeof retained && ia_close(&s) == IA_BUSY && ia_post(s, command, user) == IA_OK)
        memcpy(retained, v->payload, v->length);
    ia_unsubscribe(&once);
    return IA_ALLOW;
}
static uint32_t hook(void* user, const ia_view* view, ia_edit* edit) {
    if (user)
        ++unknown;
    if (view->phase == IA_ON) {
        if (view->sequence <= last)
            return IA_DENY;
        last = view->sequence;
    }
    if (view->version != IA_VERSION || view->size < sizeof(ia_view) || strcmp(view->session, "sample"))
        return IA_DENY;
    if (view->phase == IA_ON && view->kind == IA_DELTA && view->length && view->sequence)
        ++deltas;
    if (view->phase == IA_BEFORE && ia_replace_arguments(edit, "{}", 2) != IA_OK)
        return IA_DENY;
    if (view->phase == IA_AFTER && view->outcome == IA_COMPLETED && view->operation)
        ++outcomes;
    return IA_ALLOW;
}
int main(void) {
    ia_callbacks cb = {0, NULL, observe, request, NULL};
    ia_session* s = NULL;
    CHECK(ia_open(&cb, &s) == IA_INVALID);
    cb.version = ia_version();
    cb.input = input;
    cb.capabilities = IA_INPUT_IMAGE;
    ia_agent* a = NULL;
    ia_subscription *eventsSub = NULL, *before = NULL, *after = NULL;
    ia_hook h = {sizeof(ia_hook), IA_VERSION, IA_ON, IA_DELTA, NULL, hook, NULL};
    CHECK(ia_create(&a) == IA_OK && ia_open_session(a, "sample", &cb, &s) == IA_OK);
    CHECK(ia_subscribe(a, NULL, &h, &eventsSub) == IA_OK);
    ia_subscription* future = NULL;
    ia_hook other = h;
    other.user = s;
    other.kind = 100000;
    CHECK(ia_subscribe(NULL, s, &other, &future) == IA_OK);
    other.kind = IA_DELTA;
    other.callback = copy_delta;
    CHECK(ia_subscribe(NULL, s, &other, &once) == IA_OK);
    h.size = 0;
    CHECK(ia_subscribe(NULL, s, &h, &before) == IA_INVALID);
    h.size = sizeof h;
    h.phase = IA_BEFORE;
    h.name = "history_search";
    CHECK(ia_subscribe(NULL, s, &h, &before) == IA_OK);
    h.phase = IA_AFTER;
    CHECK(ia_subscribe(NULL, s, &h, &after) == IA_OK);
    int starts = 0;
    CHECK(ia_set_event_log(s, IA_LOG_INFO, NULL, NULL) == IA_INVALID);
    CHECK(ia_set_event_log(s, IA_LOG_INFO, log_event, &starts) == IA_OK);
    CHECK(ia_submit(s, "Hi", 2) == IA_OK && current && starts == 1);
    CHECK(ia_set_event_log(s, IA_LOG_OFF, NULL, NULL) == IA_OK);
    CHECK(ia_submit(s, "Hi", 2) == IA_BUSY);
    char text[] = "Hello";
    CHECK(ia_delta(s, current, 0, text, 5, 1) == IA_OK);
    memset(text, 0, sizeof text);
    CHECK(ia_drain(s) == IA_OK && !once && !memcmp(retained, "Hello", 5));
    CHECK(ia_poll(s) == IA_OK && posted == 1);
    CHECK(ia_finish(s, current) == IA_OK && ia_finish(s, current) == IA_STALE);
    char* answer = NULL;
    size_t len = 0;
    CHECK(ia_last_answer(s, &answer, &len) == IA_OK);
    ia_frame image = {IA_IMAGE, "a\0b", 3, 0, 0, "image/png"};
    CHECK(ia_submit_frame(s, "picture", 7, &image) == IA_OK && images == 1);
    CHECK(ia_output(s, current, &image) == IA_OK && images == 2 && starts == 1);
    CHECK(ia_delta(s, current, 0, "again", 5, 1) == IA_OK);
    CHECK(ia_cancel(s) == IA_OK && ia_output(s, current, &image) == IA_STALE);
    uint64_t op = 0;
    CHECK(ia_invoke(s, "history_search", "invalid", &op) == IA_OK);
    for (int i = 0; i < 100000; ++i) {
        CHECK(ia_poll(s) == IA_OK && ia_drain(s) == IA_OK);
        if (outcomes)
            break;
    }
    CHECK(outcomes == 1 && deltas == 2 && posted == 1 && !unknown);
    CHECK(ia_invoke(s, "history_search", "{}", &op) == IA_OK);
    CHECK(ia_cancel_operation(s, op) == IA_OK && ia_cancel_operation(s, op) == IA_STALE);
    CHECK(ia_approve(s, op, 1) == IA_STALE);
    ia_unsubscribe(&future);
    ia_unsubscribe(&before);
    ia_unsubscribe(&after);
    ia_unsubscribe(&eventsSub);
    ia_release(&a);
    CHECK(ia_close(&s) == IA_OK && !s && len == 5 && !strcmp(answer, "Hello"));
    ia_free(answer);
    int count = events;
    CHECK(ia_cancel(s) == IA_INVALID && count == events && events >= 4);
    return 0;
}

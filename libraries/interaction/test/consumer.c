#include "interaction/interaction.h"
#include <string.h>
#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr))                                                                                         \
            return __LINE__;                                                                                 \
    } while (0)
static uint64_t current;
static int events;
static void observe(void* u, int kind, uint64_t id, const void* data, size_t n) { ++events; }
static void request(void* u, uint64_t op, const char* text, size_t length) { current = op; }
int main(void) {
    ia_callbacks cb = {0, NULL, observe, request, NULL};
    ia_session* s = NULL;
    CHECK(ia_open(&cb, &s) == IA_INVALID);
    cb.version = ia_version();
    CHECK(cb.version == IA_VERSION && ia_open(&cb, &s) == IA_OK);
    CHECK(ia_submit(s, "Hi", 2) == IA_OK && current);
    CHECK(ia_submit(s, "Hi", 2) == IA_BUSY);
    CHECK(ia_delta(s, current, 0, "Hello", 5, 1) == IA_OK);
    CHECK(ia_finish(s, current) == IA_OK && ia_finish(s, current) == IA_STALE);
    char* answer = NULL;
    size_t len = 0;
    CHECK(ia_last_answer(s, &answer, &len) == IA_OK);
    CHECK(ia_close(&s) == IA_OK && !s && len == 5 && !strcmp(answer, "Hello"));
    ia_free(answer);
    int count = events;
    CHECK(ia_cancel(s) == IA_INVALID && count == events && events >= 4);
    return 0;
}

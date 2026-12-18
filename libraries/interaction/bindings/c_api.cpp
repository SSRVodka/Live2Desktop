#include "interaction/interaction.h"
#include "interaction/session.h"
#include <cstdlib>
#include <cstring>
using namespace interaction;
static_assert(static_cast<int>(Kind::Failure) == IA_FAILURE);
struct ia_session final : IAgentBackend, SessionServices {
    ia_callbacks callbacks;
    Session session{*this, *this};
    Operation current = 0;
    int depth = 0;
    explicit ia_session(ia_callbacks cb) : callbacks(cb) {
        session.subscribe([this](const Event& e) {
            if (e.kind == Kind::RunCompleted || e.kind == Kind::RunFailed || e.kind == Kind::RunCancelled)
                current = 0;
            callbacks.event(callbacks.user, int(e.kind), e.operation, e.payload.data(), e.payload.size());
        });
    }
    Capabilities capabilities() const override {
        Capabilities c;
        c.speech = false;
        return c;
    }
    void request(Operation id, const std::vector<Message>& messages) override {
        current = id;
        const auto& text = messages.back().text;
        callbacks.request(callbacks.user, id, text.data(), text.size());
    }
    void cancelRequest() override {
        if (callbacks.cancel)
            callbacks.cancel(callbacks.user, current);
    }
    void runTools(Operation, std::vector<ToolCall>) override {}
};
template <class F> static ia_status protect(ia_session* s, F f) {
    if (!s)
        return IA_INVALID;
    ++s->depth;
    ia_status result = IA_ERROR;
    try {
        result = f();
    } catch (...) {
    }
    --s->depth;
    return result;
}
uint32_t ia_version() { return IA_VERSION; }
ia_status ia_open(const ia_callbacks* cb, ia_session** out) {
    if (!cb || !out || cb->version != IA_VERSION || !cb->event || !cb->request)
        return IA_INVALID;
    try {
        *out = new ia_session(*cb);
        return IA_OK;
    } catch (...) {
        return IA_ERROR;
    }
}
ia_status ia_submit(ia_session* s, const char* p, size_t n) {
    if (!p || !n)
        return IA_INVALID;
    return protect(s, [&] {
        if (!s->session.state().ready())
            return IA_BUSY;
        return s->session.submit(std::string(p, n)) ? IA_OK : IA_INVALID;
    });
}
ia_status ia_delta(ia_session* s, uint64_t id, uint64_t seq, const char* p, size_t n, int committed) {
    if (!p || !n)
        return IA_INVALID;
    return protect(s, [&] {
        if (!id || id != s->current)
            return IA_STALE;
        auto flow = s->session.receive(id, {Modality::Text, std::string(p, n), seq}, committed);
        return flow == Flow::Accepted ? IA_OK : flow == Flow::Duplicate ? IA_STALE : IA_ERROR;
    });
}
ia_status ia_finish(ia_session* s, uint64_t id) {
    return protect(s, [&] {
        if (!id || s->current != id)
            return IA_STALE;
        s->session.reply(id, {});
        return IA_OK;
    });
}
ia_status ia_cancel(ia_session* s) {
    return protect(s, [&] {
        s->session.cancel();
        return IA_OK;
    });
}
ia_status ia_last_answer(ia_session* s, char** out, size_t* size) {
    if (!s || !out || !size)
        return IA_INVALID;
    for (auto i = s->snapshot().rbegin(); i != s->snapshot().rend(); ++i) {
        if (i->role != "assistant")
            continue;
        auto* buffer = static_cast<char*>(std::malloc(i->text.size() + 1));
        if (!buffer)
            return IA_ERROR;
        *out = buffer;
        *size = i->text.size();
        std::memcpy(buffer, i->text.c_str(), *size + 1);
        return IA_OK;
    }
    return IA_STALE;
}
void ia_free(void* p) { std::free(p); }
ia_status ia_close(ia_session** handle) {
    if (!handle || !*handle)
        return IA_INVALID;
    if ((*handle)->depth)
        return IA_BUSY;
    auto result = ia_cancel(*handle);
    delete *handle;
    *handle = nullptr;
    return result;
}

#include "interaction/interaction.h"
#include "interaction/session.h"
#include "interaction/logging.h"
#include <cstdlib>
#include <cstring>
using namespace interaction;
static_assert(static_cast<int>(Kind::Failure) == IA_FAILURE);
static_assert(static_cast<int>(EventLevel::Debug) == IA_LOG_DEBUG);
struct ia_session final : IAgentBackend, SessionServices {
    ia_callbacks callbacks;
    EventLog log;
    Session session{*this, *this};
    Operation current = 0;
    int depth = 0;
    explicit ia_session(ia_callbacks cb) : callbacks(cb) {
        session.subscribe([this](const Event& e) {
            log(e);
            if (e.kind == Kind::RunCompleted || e.kind == Kind::RunFailed || e.kind == Kind::RunCancelled)
                current = 0;
            if (e.frame) {
                const auto& f = *e.frame;
                ia_frame frame{int(e.kind), f.bytes.data(), f.bytes.size(),
                               f.sequence,  f.timestampUs,  f.format.c_str()};
                callbacks.event(callbacks.user, int(e.kind), e.operation, &frame, sizeof(frame));
            } else
                callbacks.event(callbacks.user, int(e.kind), e.operation, e.payload.data(), e.payload.size());
        });
    }
    Capabilities capabilities() const override {
        Capabilities c;
        c.image = callbacks.capabilities & IA_INPUT_IMAGE;
        c.audioInput = callbacks.capabilities & IA_INPUT_AUDIO;
        c.audioOutput = callbacks.capabilities & IA_OUTPUT_AUDIO;
        return c;
    }
    void request(Operation id, const std::vector<Message>& messages) override {
        current = id;
        for (const auto& f : messages.back().attachments) {
            ia_frame frame{f.kind == Modality::Image ? IA_IMAGE : IA_AUDIO,
                           f.bytes.data(),
                           f.bytes.size(),
                           f.sequence,
                           f.timestampUs,
                           f.format.c_str()};
            callbacks.input(callbacks.user, id, &frame);
        }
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
ia_status ia_set_event_log(ia_session* s, int threshold, ia_log_sink sink, void* user) {
    if (!s || threshold < IA_LOG_OFF || threshold > IA_LOG_DEBUG || (threshold && !sink))
        return IA_INVALID;
    if (s->depth)
        return IA_BUSY;
    return protect(s, [&] {
        if (threshold == IA_LOG_OFF)
            s->log = {};
        else {
            auto write = [sink, user](EventLevel level, const std::string& line) {
                sink(user, static_cast<int>(level), line.c_str());
            };
            s->log = {static_cast<EventLevel>(threshold), write};
        }
        return IA_OK;
    });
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
static bool valid(const ia_frame* f) {
    return f && (f->kind == IA_IMAGE || f->kind == IA_AUDIO) && f->data && f->length &&
           f->length <= 16 * 1024 * 1024 && f->format;
}
static Frame copyFrame(const ia_frame& f) {
    return {f.kind == IA_IMAGE ? Modality::Image : Modality::Audio,
            std::string(static_cast<const char*>(f.data), f.length), f.sequence, f.timestamp_us, f.format};
}
ia_status ia_submit_frame(ia_session* s, const char* p, size_t n, const ia_frame* f) {
    if (!valid(f) || (!p && n) || !s || !s->callbacks.input)
        return IA_INVALID;
    return protect(s, [&] {
        if (!s->session.state().ready())
            return IA_BUSY;
        return s->session.submit(std::string(p ? p : "", n), {copyFrame(*f)}) ? IA_OK : IA_INVALID;
    });
}
ia_status ia_output(ia_session* s, uint64_t id, const ia_frame* f) {
    if (!valid(f))
        return IA_INVALID;
    return protect(s, [&] {
        if (!id || s->current != id)
            return IA_STALE;
        auto result = s->session.receive(id, copyFrame(*f));
        if (result == Flow::Full)
            return IA_BUSY;
        if (result == Flow::Duplicate)
            return IA_STALE;
        return result == Flow::Accepted ? IA_OK : IA_ERROR;
    });
}
ia_status ia_delta(ia_session* s, uint64_t id, uint64_t seq, const char* p, size_t n, int committed) {
    if (!p || !n)
        return IA_INVALID;
    return protect(s, [&] {
        if (!id || id != s->current)
            return IA_STALE;
        auto flow = s->session.receive(id, {Modality::Text, std::string(p, n), seq}, committed);
        if (flow == Flow::Full)
            return IA_BUSY;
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

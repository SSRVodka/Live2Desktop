#include "agent/agent.h"
#include "agent/session.h"
#include "agent/logging.h"
#include <cstdlib>
#include <cstring>
using namespace agent;
static_assert(static_cast<int>(Kind::Failure) == IA_FAILURE);
static_assert(static_cast<int>(EventLevel::Debug) == IA_LOG_DEBUG);
static_assert(static_cast<int>(Kind::ToolFailed) == IA_TOOL_FAILED);
struct ia_agent {
    Hooks hooks;
};
struct ia_edit {
    Request& request;
};
struct ia_subscription {
    Subscription registration;
};
static thread_local bool inHook = false;
struct ia_session final : ModelProvider, SessionServices {
    ia_callbacks callbacks;
    EventLog log;
    Operation current = 0;
    int depth = 0;
    Session session;
    explicit ia_session(ia_callbacks cb, const char* id, const Hooks* parent)
        : callbacks(cb), session(id, {}, parent, this, this) {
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
    void request(Operation id, const ModelRequest& input) override {
        const auto& messages = input.messages;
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
};
template <class F> static ia_status protect(ia_session* s, F f) {
    if (!s)
        return IA_INVALID;
    if (inHook)
        return IA_BUSY;
    ++s->depth;
    ia_status result = IA_ERROR;
    try {
        result = f();
    } catch (...) {
    }
    --s->depth;
    return result;
}
uint32_t ia_version() {
    return IA_VERSION;
}
ia_status ia_open(const ia_callbacks* cb, ia_session** out) {
    return ia_open_session(nullptr, "default", cb, out);
}
ia_status ia_open_session(ia_agent* a, const char* id, const ia_callbacks* cb, ia_session** out) {
    if (!id || !cb || !out || cb->version != IA_VERSION || !cb->event || !cb->request)
        return IA_INVALID;
    try {
        *out = new ia_session(*cb, id, a ? &a->hooks : nullptr);
        return IA_OK;
    } catch (...) {
        return IA_ERROR;
    }
}
ia_status ia_set_event_log(ia_session* s, int threshold, ia_log_sink sink, void* user) {
    if (!s || threshold < IA_LOG_OFF || threshold > IA_LOG_DEBUG || (threshold && !sink))
        return IA_INVALID;
    if (inHook || s->depth)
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
    if (inHook)
        return IA_BUSY;
    if (!s || !out || !size)
        return IA_INVALID;
    for (auto i = s->session.state().history.rbegin(); i != s->session.state().history.rend(); ++i) {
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
void ia_free(void* p) {
    std::free(p);
}
ia_status ia_close(ia_session** handle) {
    if (inHook)
        return IA_BUSY;
    if (!handle || !*handle)
        return IA_INVALID;
    if ((*handle)->depth)
        return IA_BUSY;
    auto result = ia_cancel(*handle);
    delete *handle;
    *handle = nullptr;
    return result;
}
ia_status ia_create(ia_agent** a) {
    if (!a)
        return IA_INVALID;
    try {
        *a = new ia_agent;
        return IA_OK;
    } catch (...) {
        return IA_ERROR;
    }
}
void ia_release(ia_agent** a) {
    if (a) {
        delete *a;
        *a = nullptr;
    }
}
static uint32_t deliver(const ia_hook& hook, ia_view& view, const std::string& session,
                        const std::string& name, const std::string& text, ia_edit* edit = nullptr) {
    view.size = sizeof(view);
    view.version = IA_VERSION;
    view.phase = hook.phase;
    view.session = session.c_str();
    view.name = name.c_str();
    view.payload = text.data();
    view.length = text.size();
    struct Guard {
        Guard() { inHook = true; }
        ~Guard() { inHook = false; }
    } guard;
    return hook.callback(hook.user, &view, edit);
}
ia_status ia_subscribe(ia_agent* a, ia_session* s, const ia_hook* spec, ia_subscription** out) {
    if (bool(a) == bool(s) || !spec || !out || spec->size < sizeof(ia_hook) || spec->version != IA_VERSION ||
        !spec->callback || spec->phase > IA_ON)
        return IA_INVALID;
    try {
        auto& hooks = a ? a->hooks : s->session.hooks();
        auto h = *spec;
        std::string name = h.name ? h.name : "";
        auto sub = std::make_unique<ia_subscription>();
        if (h.phase == IA_ON) {
            auto observe = [h](const Event& e) {
                ia_view v{};
                v.kind = uint32_t(e.kind);
                v.operation = e.operation;
                v.sequence = e.sequence;
                v.run = e.run;
                v.parent = e.parent;
                v.timestamp_us =
                    std::chrono::duration_cast<std::chrono::microseconds>(e.timestamp.time_since_epoch())
                        .count();
                deliver(h, v, e.session, e.name, e.payload);
            };
            sub->registration =
                h.kind == IA_ALL_EVENTS ? hooks.on(observe) : hooks.on(static_cast<Kind>(h.kind), observe);
        } else if (h.phase == IA_AFTER) {
            sub->registration = hooks.after(name, [h](const Outcome& r) {
                ia_view v{};
                v.operation = r.id;
                v.run = r.run;
                v.parent = r.parent;
                v.outcome = uint32_t(r.status);
                deliver(h, v, r.session, r.name, r.result);
            });
        } else {
            sub->registration = hooks.before(
                name,
                [h](Request& r) {
                    ia_edit edit{r};
                    ia_view v{};
                    v.operation = r.id;
                    v.run = r.run;
                    v.parent = r.parent;
                    auto args = r.arguments;
                    auto d = deliver(h, v, r.session, r.name, args, h.phase == IA_BEFORE ? &edit : nullptr);
                    return d <= IA_REQUIRE_APPROVAL ? Decision(d) : Decision::Deny;
                },
                h.phase == IA_POLICY ? Phase::Policy : Phase::Edit);
        }
        *out = sub.release();
        return IA_OK;
    } catch (...) {
        return IA_ERROR;
    }
}
void ia_unsubscribe(ia_subscription** s) {
    if (s) {
        delete *s;
        *s = nullptr;
    }
}
ia_status ia_replace_arguments(ia_edit* edit, const char* p, size_t n) {
    if (!edit || !p || n > 1024 * 1024)
        return IA_INVALID;
    try {
        edit->request.arguments.assign(p, n);
        return IA_OK;
    } catch (...) {
        return IA_ERROR;
    }
}
ia_status ia_invoke(ia_session* s, const char* name, const char* args, uint64_t* id) {
    if (!name || !args || !id)
        return IA_INVALID;
    return protect(s, [&] {
        *id = s->session.invoke(name, args);
        return IA_OK;
    });
}
ia_status ia_approve(ia_session* s, uint64_t id, int allow) {
    return protect(s, [&] { return s->session.approve(id, allow) ? IA_OK : IA_STALE; });
}
ia_status ia_cancel_operation(ia_session* s, uint64_t id) {
    return protect(s, [&] { return s->session.cancelOperation(id) ? IA_OK : IA_STALE; });
}
ia_status ia_post(ia_session* s, ia_command command, void* user) {
    if (!s || !command)
        return IA_INVALID;
    try {
        s->session.post([=](Session&) { command(user, s); });
        return IA_OK;
    } catch (...) {
        return IA_ERROR;
    }
}
ia_status ia_poll(ia_session* s) {
    return protect(s, [&] {
        s->session.poll();
        return IA_OK;
    });
}
ia_status ia_drain(ia_session* s) {
    return protect(s, [&] {
        s->session.hooks().drain();
        return IA_OK;
    });
}

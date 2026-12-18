#include "agent/hooks.h"
#include "agent/session.h"
#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <optional>

namespace agent {
struct HookSlot {
    std::atomic<bool> active{true};
    std::recursive_mutex running;
    std::string name;
    Phase phase{};
    std::optional<Kind> kind;
    Hooks::Before before;
    Hooks::After after;
    Hooks::Observer on;
    std::shared_ptr<std::atomic<uint64_t>> version;
};
Subscription::~Subscription() {
    reset();
}
Subscription& Subscription::operator=(Subscription&& other) noexcept {
    if (this != &other) {
        reset();
        slot = std::move(other.slot);
    }
    return *this;
}
void Subscription::reset() {
    if (auto s = std::move(slot)) {
        s->active = false;
        if (s->before)
            ++*s->version;
        std::lock_guard<std::recursive_mutex> wait(s->running);
    }
}
struct Hooks::State {
    using Slot = std::shared_ptr<HookSlot>;
    std::shared_ptr<State> parent;
    std::shared_ptr<std::atomic<uint64_t>> version = std::make_shared<std::atomic<uint64_t>>(0);
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::weak_ptr<HookSlot>> slots;
    std::deque<std::function<void()>> queue;
    std::thread worker;
    bool closing = false, working = false, gap = false;
    size_t eventBytes = 0;
    std::vector<Slot> snapshot() {
        auto list = parent ? parent->snapshot() : std::vector<Slot>{};
        std::lock_guard lock(mutex);
        for (auto& ref : slots)
            if (auto s = ref.lock(); s && s->active)
                list.push_back(std::move(s));
        return list;
    }
    static void call(const Slot& s, const std::function<void()>& f) {
        std::lock_guard lock(s->running);
        if (s->active)
            f();
    }
    void loop() {
        std::unique_lock lock(mutex);
        for (;;) {
            cv.wait(lock, [&] { return closing || !queue.empty(); });
            if (queue.empty())
                return;
            auto task = std::move(queue.front());
            queue.pop_front();
            working = true;
            lock.unlock();
            task();
            lock.lock();
            working = false;
            cv.notify_all();
        }
    }
    void enqueue(std::function<void()> f) {
        if (!worker.joinable())
            worker = std::thread([this] { loop(); });
        queue.emplace_back(std::move(f));
        cv.notify_all();
    }
    ~State() {
        {
            std::lock_guard lock(mutex);
            closing = true;
            cv.notify_all();
        }
        if (worker.joinable())
            worker.join();
    }
};
Hooks::Hooks(const Hooks* parent) : state(std::make_shared<State>()) {
    if (parent)
        state->parent = parent->state;
}
Hooks::~Hooks() = default;
Subscription Hooks::add(std::shared_ptr<HookSlot> s) {
    std::lock_guard lock(state->mutex);
    auto& refs = state->slots;
    refs.erase(std::remove_if(refs.begin(), refs.end(), [](auto& r) { return r.expired(); }), refs.end());
    s->version = state->version;
    if (s->before)
        ++*s->version;
    refs.push_back(s);
    return Subscription(std::move(s));
}
Subscription Hooks::before(std::string name, Before fn, Phase phase) {
    auto s = std::make_shared<HookSlot>();
    s->name = std::move(name);
    s->phase = phase;
    s->before = std::move(fn);
    return add(s);
}
Subscription Hooks::after(std::string name, After fn) {
    auto s = std::make_shared<HookSlot>();
    s->name = std::move(name);
    s->after = std::move(fn);
    return add(s);
}
Subscription Hooks::on(Kind kind, Observer fn) {
    auto s = std::make_shared<HookSlot>();
    s->kind = kind;
    s->on = std::move(fn);
    return add(s);
}
Subscription Hooks::on(Observer fn) {
    auto s = std::make_shared<HookSlot>();
    s->on = std::move(fn);
    return add(s);
}
uint64_t Hooks::revision() const {
    return state->version->load() + (state->parent ? state->parent->version->load() : 0);
}
Decision Hooks::evaluate(Request& r, Phase phase) const {
    Decision result = Decision::Allow;
    for (auto& s : state->snapshot()) {
        if (!s->before || s->phase != phase || (!s->name.empty() && s->name != r.name))
            continue;
        const auto old = r.arguments;
        Decision d = Decision::Deny;
        try {
            State::call(s, [&] { d = s->before(r); });
        } catch (...) {
            return Decision::Deny;
        }
        if ((d != Decision::Allow && d != Decision::RequireApproval) ||
            (phase == Phase::Policy && r.arguments != old))
            return Decision::Deny;
        if (d == Decision::RequireApproval)
            result = d;
    }
    return result;
}
void Hooks::finish(const Outcome& result) {
    auto slots = state->snapshot();
    slots.erase(
        std::remove_if(slots.begin(), slots.end(),
                       [&](auto& s) { return !s->after || (!s->name.empty() && s->name != result.name); }),
        slots.end());
    if (slots.empty())
        return;
    std::lock_guard lock(state->mutex);
    state->enqueue([slots = std::move(slots), result] {
        for (auto& s : slots)
            try {
                State::call(s, [&] { s->after(result); });
            } catch (...) {
            }
    });
}
void Hooks::publish(const Event& e) {
    auto slots = state->snapshot();
    if (std::none_of(slots.begin(), slots.end(),
                     [&](auto& s) { return s->on && (!s->kind || *s->kind == e.kind); }))
        return;
    std::lock_guard lock(state->mutex);
    if (state->gap)
        return;
    const bool overflow =
        state->queue.size() >= 256 || e.payload.size() + state->eventBytes > 8 * 1024 * 1024;
    state->gap = overflow;
    Event copy = overflow ? Event{Kind::Overflow, e.operation, e.sequence, {},          e.run,
                                  nullptr,        e.session,   {},         e.timestamp, e.parent}
                          : e;
    state->eventBytes += copy.payload.size();
    copy.frame = nullptr; // Raw frames only live on the media path.
    state->enqueue([p = state.get(), slots = std::move(slots), copy = std::move(copy), overflow] {
        {
            std::lock_guard guard(p->mutex);
            p->eventBytes -= copy.payload.size();
            if (overflow)
                p->gap = false;
        }
        for (auto& s : slots)
            if (s->on && (overflow || !s->kind || *s->kind == copy.kind))
                try {
                    State::call(s, [&] { s->on(copy); });
                } catch (...) {
                }
    });
}
void Hooks::drain() {
    std::unique_lock lock(state->mutex);
    if (state->worker.get_id() == std::this_thread::get_id())
        return;
    state->cv.wait(lock, [&] { return !state->working && state->queue.empty(); });
}
} // namespace agent

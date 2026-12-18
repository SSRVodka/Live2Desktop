#pragma once
#include "stream.h"
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace agent {
struct Event;
enum class Kind;
enum class Decision { Allow, Deny, RequireApproval };
enum class Phase { Edit, Policy };
enum class Status { Completed, Denied, Failed, Cancelled };
struct Request {
    const Operation id;
    const std::string session, name;
    std::string arguments;
    const Operation run = 0, parent = 0;
};
struct Outcome {
    Operation id;
    std::string session, name;
    Status status;
    std::string result;
    Operation run = 0, parent = 0;
};
struct HookSlot;
class Subscription {
    std::shared_ptr<HookSlot> slot;

  public:
    explicit Subscription(std::shared_ptr<HookSlot> s = {}) : slot(std::move(s)) {}
    Subscription(Subscription&&) noexcept = default;
    Subscription& operator=(Subscription&&) noexcept;
    ~Subscription();
    void reset();
};

// A trusted agent owner can attach hooks across its sessions. Session registrations are local.
class Hooks {
  public:
    using Before = std::function<Decision(Request&)>;
    using After = std::function<void(const Outcome&)>;
    using Observer = std::function<void(const Event&)>;
    explicit Hooks(const Hooks* parent = nullptr);
    ~Hooks();
    Hooks(const Hooks&) = delete;
    Subscription before(std::string name, Before fn, Phase phase = Phase::Edit);
    Subscription after(std::string name, After fn);
    Subscription on(Kind kind, Observer fn);
    Subscription on(Observer fn);
    void drain();

  private:
    friend class Session;
    friend class Runtime;
    void publish(const Event&);
    void finish(const Outcome&);
    // Called on the tool worker. The owner must still validate the edited arguments.
    Decision evaluate(Request&, Phase) const;
    uint64_t revision() const;
    struct State;
    std::shared_ptr<State> state;
    Subscription add(std::shared_ptr<HookSlot>);
};
} // namespace agent

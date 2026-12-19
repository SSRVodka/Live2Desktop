#include "runtime.h"
#include "agent/openai.h"
#include <algorithm>
#include <utility>
#include <stdexcept>

namespace agent {
namespace {
SessionServices silent;
}
Agent::Agent(ModuleConfig options)
    : settings(std::move(options)), resources(std::make_shared<AgentResources>()) {}
Agent Agent::open(const std::filesystem::path& file, std::filesystem::path data) {
    auto opts = ModuleConfig::load(file);
    opts.dataDirectory = data.empty() ? file.parent_path() / "data" : std::move(data);
    auto errors = opts.resolveCredentials();
    if (!errors.empty())
        throw std::invalid_argument(errors.front());
    return Agent(std::move(opts));
}
std::unique_ptr<Session> Agent::openSession(std::string id, SessionServices* devices,
                                            ModelProvider* provider) {
    return std::make_unique<Session>(std::move(id), settings, &registrations, devices, provider, resources);
}
Session::Session(ModelProvider& p, SessionServices& io) : Session("default", {}, nullptr, &io, &p) {}
Session::Session(std::string id, const ModuleConfig& options, const Hooks* parent, SessionServices* io,
                 ModelProvider* p, std::shared_ptr<AgentResources> shared)
    : conversation(std::move(id)), observers(parent), provider(p), services(io ? io : &silent),
      resources(std::move(shared)), data{history} {
    validateConversationId(conversation);
    if (resources && resources->open.count(conversation))
        throw std::logic_error("Conversation is already open");
    runtime = std::make_unique<Runtime>(*this, options);
    if (resources)
        resources->open.insert(conversation);
    if (!history.empty())
        messageId = history.back().id;
}
Session::~Session() {
    closing = true;
    if (data.generation != Generation::Idle) {
        data.generation = Generation::Idle;
        abandon();
        notify(Kind::RunCancelled, run);
    }
    for (auto& [_, job] : runtime->jobs)
        if (!job->terminal)
            runtime->complete(*job, Status::Cancelled, {});
    runtime->jobs.clear();
    observers.drain();
    if (resources)
        resources->open.erase(conversation);
}
void Session::setServices(SessionServices* devices) {
    dispatch([this, devices] {
        if (data.capture != Capture::Idle)
            interrupt();
        stopSpeech();
        services = devices ? devices : &silent;
    });
}
Capabilities Session::capabilities() const {
    return provider ? provider->capabilities()
                    : Capabilities{bool(runtime->config.llm), runtime->config.llm.images};
}
bool Session::toolsReady() const {
    return runtime->ready;
}
void Session::store(Message m) {
    m.id = ++messageId;
    if (m.role == "assistant" && !runtime->reasoning.empty())
        runtime->repository.continuation.emplace(m.id, std::exchange(runtime->reasoning, {}));
    history.push_back(std::move(m));
}
void Session::setReasoning(Operation id, std::string text) {
    if (accepts(id))
        runtime->reasoning = std::move(text);
}
void Session::abandon() {
    runtime->cancel();
    if (provider && !closing)
        provider->cancelRequest();
    for (size_t i = turnStart; i < history.size(); ++i)
        runtime->repository.continuation.erase(history[i].id);
    if (std::any_of(history.begin() + turnStart, history.end(), [](auto& m) {
            return m.role == "tool" &&
                   (m.toolStatus == "completed" || m.toolStatus == "failed" || m.toolStatus == "interrupted");
        })) {
        for (size_t i = turnStart; i < history.size(); ++i)
            history[i].interrupted = true;
        try {
            runtime->repository.save(history, turnStart);
        } catch (...) {
            data.error = "Unable to persist interrupted tools";
        }
    } else
        history.resize(turnStart);
    runtime->endTurn();
}
std::vector<Message> Session::page(uint64_t before, size_t limit) const {
    auto end = before ? std::lower_bound(history.begin(), history.end(), before,
                                         [](auto& m, uint64_t id) { return m.id < id; })
                      : history.end();
    return {end - std::min({limit, size_t(end - history.begin()), size_t(200)}), end};
}
void Session::post(std::function<void(Session&)> command) {
    std::lock_guard lock(runtime->postMutex);
    runtime->posted.push_back(std::move(command));
}
void Session::poll() {
    dispatch([this] { runtime->poll(); });
}
void Session::stopPlayback() {
    dispatch([this] {
        speechFailed = true;
        stopSpeech();
    });
}
Runtime::Runtime(Session& s, const ModuleConfig& cfg)
    : session(s), config(cfg), repository(cfg, s.id(), s.history) {
    discoverSkills();
    ready = mcp.start(config);
    builtins();
    retainPinned();
}
Runtime::~Runtime() {
    for (auto& [_, job] : jobs)
        job->cancel = true;
    jobs.clear();
}
void Runtime::poll() {
    std::deque<std::function<void(Session&)>> queue;
    {
        std::lock_guard lock(postMutex);
        queue.swap(posted);
    }
    for (auto& command : queue)
        session.dispatch([this, f = std::move(command)] { f(session); });
    if (http)
        http->poll();
    for (auto it = jobs.begin(); it != jobs.end();) {
        auto& j = *it->second;
        if (!j.terminal)
            step(j);
        auto ready = [](auto& f) {
            return !f.valid() || f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        };
        if (j.terminal && ready(j.task) && ready(j.checks))
            it = jobs.erase(it);
        else
            ++it;
    }
}
void Runtime::request() {
    if (++rounds > 32) {
        session.fail(session.generation, "Tool round limit reached");
        return;
    }
    try {
        auto tools = definitions();
        auto input = context(false, tools);
        auto caps = session.capabilities();
        for (auto& m : input) {
            if (m.attachments.empty())
                continue;
            auto& policy = session.allowAttachments;
            if (policy && !policy(m, config.llm.endpoint))
                m.attachments.clear();
            else
                m.attachments.erase(std::remove_if(m.attachments.begin(), m.attachments.end(),
                                                   [&](auto& f) {
                                                       return f.kind == Modality::Image ? !caps.image
                                                                                        : !caps.audioInput;
                                                   }),
                                    m.attachments.end());
        }
        if (session.provider) {
            session.provider->request(session.generation, {std::move(input), prompt(), std::move(tools)});
            return;
        }
        auto body = openai::chatRequest(input, config.llm.model, prompt(), config.llm.stream, tools,
                                        config.llm.extraBody, repository.continuation);
        http = Http::start(session, session.generation, config.llm, std::move(body), !tools.empty());
    } catch (const std::exception&) {
        session.fail(session.generation, "Cannot construct request within context budget");
    }
}
void Runtime::endTurn() {
    http.reset();
    for (auto& [name, _] : activeSkills)
        session.notify(Kind::SkillDeactivated, session.run, name);
    activeSkills.clear();
    reasoning.clear();
    rounds = 0;
}
void Runtime::cancel() {
    http.reset();
    remaining = 0;
    for (auto& [_, job] : jobs)
        if (!job->terminal && (job->batch || job->user))
            complete(*job, Status::Cancelled, {});
}
} // namespace agent

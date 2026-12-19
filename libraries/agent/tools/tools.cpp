#include "core/runtime.h"
#include "platform.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <curl/curl.h>
#include <sstream>
namespace agent {
namespace {
using Json = nlohmann::json;
using namespace std::chrono_literals;
const std::string emptyObject = R"({"type":"object","properties":{},"additionalProperties":false})";
const std::string named = R"({"type":"object","properties":{"name":{"type":"string"}},"required":["name"]})";
Json specification(const Tool& t) {
    return {{"name", t.name}, {"description", t.description}, {"parameters", Json::parse(t.schema)}};
}
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return s;
}
bool validate(const std::string& schema, const std::string& input) {
    auto j = Json::parse(input, nullptr, false), spec = Json::parse(schema);
    if (!j.is_object() || !spec.is_object())
        return false;
    for (auto& key : spec["required"])
        if (!j.contains(key.get<std::string>()))
            return false;
    for (auto& [key, v] : j.items()) {
        if (!spec["properties"].contains(key)) {
            if (spec.contains("additionalProperties") && spec["additionalProperties"] == false)
                return false;
            continue;
        }
        auto type = spec["properties"][key].value("type", "");
        if ((type == "string" && !v.is_string()) || (type == "integer" && !v.is_number_integer()) ||
            (type == "boolean" && !v.is_boolean()) || (type == "number" && !v.is_number()) ||
            (type == "array" && !v.is_array()) || (type == "object" && !v.is_object()))
            return false;
    }
    return true;
}
ToolResult mcpResult(const std::string& raw) {
    ToolResult out;
    auto parts = Json::parse(raw);
    for (auto& part : parts)
        if (part.value("type", "") == "image") {
            auto src = part.at("data").get<std::string>();
            if (src.size() > 24 * 1024 * 1024)
                throw std::length_error("Image too large");
            std::string bytes;
            unsigned bits = 0, n = 0;
            constexpr std::string_view table =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            for (char c : src) {
                if (c == '=')
                    break;
                auto v = table.find(c);
                if (v == table.npos)
                    throw std::invalid_argument("Invalid image");
                bits = (bits << 6) | unsigned(v);
                n += 6;
                if (n >= 8) {
                    n -= 8;
                    bytes += char(bits >> n);
                }
            }
            if (bytes.size() > 16 * 1024 * 1024)
                throw std::length_error("Image too large");
            out.images.push_back(
                {Modality::Image, std::move(bytes), 0, 0, part.value("mimeType", "image/png")});
            part = {{"type", "text"}, {"text", "Image returned"}};
        }
    out.text = parts.dump();
    return out;
}
struct DeepSeekTransfer {
    std::string body;
    const std::atomic<bool>* stop = nullptr;
};
size_t deepSeekWrite(char* data, size_t size, size_t count, void* user) {
    auto& transfer = *static_cast<DeepSeekTransfer*>(user);
    transfer.body.append(data, size * count);
    return size * count;
}
int deepSeekProgress(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    const auto* stop = static_cast<const std::atomic<bool>*>(user);
    return stop && stop->load() ? 1 : 0;
}
ToolResult deepSeekTool(const DeepSeekConfig& config, const std::string& raw,
                        const std::atomic<bool>& stop, bool fetch) {
    Json args = Json::parse(raw, nullptr, false);
    if (!args.is_object())
        return {"Invalid arguments", {}, true};
    Json payload;
    std::string path;
    if (fetch) {
        const auto url = args.value("url", "");
        if (url.empty() || (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0))
            return {"The URL must use HTTP or HTTPS", {}, true};
        payload = {{"url", url}};
        path = "/v1/tools/fetch";
    } else {
        const auto query = args.value("query", "");
        if (query.empty())
            return {"The search query is required", {}, true};
        const auto count = std::clamp(args.value("count", config.count), 1, config.count);
        payload = {{"query", query}, {"count", count}, {"need_content", false}};
        path = "/v1/tools/search";
    }
    auto endpoint = config.endpoint;
    while (!endpoint.empty() && endpoint.back() == '/')
        endpoint.pop_back();
    DeepSeekTransfer transfer{{}, &stop};
    auto* easy = curl_easy_init();
    if (!easy)
        return {"Unable to initialize HTTP", {}, true};
    auto* headers = curl_slist_append(nullptr, "Content-Type: application/json");
    headers = curl_slist_append(headers, ("Authorization: Bearer " + config.api_key).c_str());
    const auto url = endpoint + path;
    curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(easy, CURLOPT_POST, 1L);
    const auto body = payload.dump();
    curl_easy_setopt(easy, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE, long(body.size()));
    curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS, long(config.timeoutMs));
    curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &deepSeekWrite);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, &deepSeekProgress);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &stop);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    const auto code = curl_easy_perform(easy);
    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(easy);
    if (code != CURLE_OK)
        return {stop.load() ? "DeepSeek request cancelled" : curl_easy_strerror(code), {}, true};
    const auto response = Json::parse(transfer.body, nullptr, false);
    if (!response.is_object())
        return {"DeepSeek returned invalid JSON", {}, true};
    if (status != 200) {
        const auto message = response.value("error", Json::object()).value("message",
                                                                             "DeepSeek request failed");
        return {message, {}, true};
    }
    if (fetch) {
        auto result = response;
        auto content = result.value("content", "");
        if (content.size() > size_t(config.maxContentChars))
            result["content"] = content.substr(0, config.maxContentChars) + "\n[content truncated]";
        return {result.dump(), {}, false};
    }
    return {response.dump(), {}, false};
}
} // namespace
bool Runtime::available(const std::string& name) const {
    if (name == "shell")
        return shellAvailable();
    if (name == "screenshot")
        return capture && capture->available();
    return true;
}
std::vector<std::string> Runtime::commandSuggestions(const std::string& input) const {
    std::vector<std::string> result;
    if (input.empty() || input.front() != '/')
        return result;
    const auto body = input.substr(1);
    const auto space = body.find_first_of(" \r\n\t");
    const auto command = body.substr(0, space);
    const auto prefix = space == body.npos ? "" : body.substr(space + 1);
    const auto add = [&](std::string value) {
        if (value.rfind(input, 0) == 0)
            result.push_back(std::move(value));
    };
    if (space == body.npos) {
        for (const auto& name : {std::string("/clear"), std::string("/compact"), std::string("/skill"),
                                 std::string("/call")})
            add(name);
        return result;
    }
    if (command == "skill") {
        for (const auto& [name, _] : skills)
            add("/skill " + name);
    } else if (command == "call") {
        const auto end = prefix.find_first_of(" \r\n\t");
        if (end != prefix.npos)
            return result;
        const auto toolPrefix = prefix.substr(0, end);
        for (const auto& [name, _] : registry)
            if (available(name) && name != toolPrefix &&
                (toolPrefix.empty() || name.rfind(toolPrefix, 0) == 0))
                result.push_back("/call " + name + " ");
    }
    return result;
}
bool Runtime::validateTool(const std::string& name, const std::string& arguments, std::string& error) const {
    const auto it = registry.find(name);
    if (it == registry.end()) {
        error = "Unknown tool: " + name;
        return false;
    }
    if (!available(name)) {
        error = "Tool unavailable: " + name;
        return false;
    }
    if (!validate(it->second.schema, arguments)) {
        error = "Invalid arguments for tool: " + name;
        return false;
    }
    return true;
}
bool Runtime::callUserTool(const std::string& command, const std::string& name, const std::string& arguments,
                           std::string& error) {
    if (session.userToolPending) {
        error = "A user tool call is already running";
        return false;
    }
    if (!validateTool(name, arguments, error))
        return false;
    const auto id = Session::allocate();
    const auto start = session.history.size();
    session.store({"user", command});
    Message pending;
    pending.role = "tool";
    pending.toolId = std::to_string(id);
    pending.toolName = name;
    pending.toolStatus = "pending";
    session.store(std::move(pending));
    const auto index = session.history.size() - 1;
    session.userToolPending = true;
    session.data.userToolPending = true;
    session.services->changed();
    schedule(name, arguments, 0, 0, nullptr, id, true, start, index);
    return true;
}
bool Runtime::pinned(const std::string& name) const {
    return std::find(config.pinnedTools.begin(), config.pinnedTools.end(), name) != config.pinnedTools.end();
}
void Runtime::retainPinned() {
    retained.clear();
    for (const auto& name : config.pinnedTools) {
        if (!registry.count(name) || builtIn.count(name)) {
            ready = false;
            continue;
        }
        retained.push_back(name);
    }
}
void Runtime::builtins() {
    auto add = [&](Tool tool) {
        auto key = tool.name;
        registry.emplace(key, std::move(tool));
    };
    if (config.search)
        add({"history_search",
             "Retrieve previous messages in this conversation",
             R"({"type":"object","properties":{"query":{"type":"string"},"limit":{"type":"integer"},"id":{"type":"integer"}}})",
             {}});
    if (config.deepseek.search)
        add({"deepseek_search",
             "Search the live web using DeepSeek and return concise structured results with source URLs.",
             R"({"type":"object","required":["query"],"properties":{"query":{"type":"string"},"count":{"type":"integer"}},"additionalProperties":false})",
             [this](auto& args, auto& stop) { return deepSeekTool(config.deepseek, args, stop, false); }});
    if (config.deepseek.fetch)
        add({"deepseek_fetch",
             "Fetch one web page through DeepSeek and return its Markdown content.",
             R"({"type":"object","required":["url"],"properties":{"url":{"type":"string"}},"additionalProperties":false})",
             [this](auto& args, auto& stop) { return deepSeekTool(config.deepseek, args, stop, true); }});
    if (!skills.empty()) {
        add({"activate_skill", "Load instructions from the skill catalog", named, {}});
        add({"skill_resource",
             "Read a file referenced by an active skill",
             R"({"type":"object","required":["name","path"],"properties":{"name":{"type":"string"},"path":{"type":"string"}}})",
             {}});
    }
    add({"discover_tools",
         "Find tools by name or keywords, or omit query to browse. Call matches directly. "
         "Pass only cursor for the next page. Available tools include ",
         R"({"type":"object","properties":{"query":{"type":"string"},"cursor":{"type":"string"}},"additionalProperties":false})",
         {}});
    if (config.shell && shellAvailable())
        add({"shell", shellDescription(),
             R"({"type":"object","required":["command"],"properties":{"command":{"type":"string"},"timeout_ms":{"type":"integer"}},"additionalProperties":false})",
             runShell});
#ifdef AGENT_SCREENSHOT
    if (config.screenshot) {
        auto& source = session.resources ? session.resources->capture : capture;
        if (!source)
            source = openCapture();
        capture = source;
        if (capture)
            add({"screenshot", "Capture the authorized display as PNG", emptyObject,
                 [source = capture](auto&, auto& stop) {
                     if (stop || !source->available())
                         return ToolResult{"Capture unavailable", {}, true};
                     return source->take(stop);
                 }});
    }
#endif
    for (const auto& [name, _] : registry)
        builtIn.insert(name);
    for (auto& [name, spec] : mcp.definitions) {
        if (name == "shell" || name == "screenshot" || name == "history_search" ||
            name == "deepseek_search" || name == "deepseek_fetch" ||
            name.rfind("action:", 0) == 0 || registry.count(name)) {
            ready = false;
            continue;
        }
        add({name, spec.first, spec.second,
             [this, name](auto& args, auto&) { return mcpResult(mcp.call(name, args)); }});
    }
}
bool Session::addTool(Tool t) {
    if (!t.execute || t.name.empty() || t.name.rfind("action:", 0) == 0 || t.name == "shell" ||
        t.name == "screenshot" || t.name == "history_search" ||
        t.name == "deepseek_search" || t.name == "deepseek_fetch")
        return false;
    if (!Json::parse(t.schema, nullptr, false).is_object())
        return false;
    auto name = t.name;
    return runtime->registry.emplace(name, std::move(t)).second;
}
std::vector<std::string> Runtime::catalog() const {
    std::vector<std::string> names;
    for (const auto& [name, tool] : registry)
        if (!builtIn.count(name) && !pinned(name) && available(name))
            names.push_back(name);
    return names;
}
std::string Runtime::definitions() const {
    Json result = Json::array();
    const auto names = catalog();
    for (const auto& [name, tool] : registry) {
        if (name == "discover_tools" && names.empty())
            continue;
        if (!available(name) || (!builtIn.count(name) &&
                                 std::find(retained.begin(), retained.end(), name) == retained.end()))
            continue;
        auto spec = specification(tool);
        if (name == "discover_tools") {
            auto& description = spec["description"].get_ref<std::string&>();
            for (const auto& entry : names)
                description += (entry == names.front() ? "" : ", ") + entry;
        }
        result.push_back({{"type", "function"}, {"function", std::move(spec)}});
    }
    return result.empty() ? "" : result.dump();
}
ToolResult Runtime::discover(std::string query, const std::string& cursor) {
    auto names = catalog();
    size_t offset = 0;
    if (!cursor.empty()) {
        auto page = std::find_if(pages.begin(), pages.end(), [&](auto& p) { return p.cursor == cursor; });
        if (!query.empty() || page == pages.end() || names != page->catalog)
            return {"Invalid or expired cursor. Restart the search.", {}, true};
        query = page->query;
        offset = page->offset;
    }
    if (query.size() > 256)
        return {"Search query too long", {}, true};
    std::istringstream words(lower(query));
    std::vector<std::string> terms;
    for (std::string word; words >> word;)
        terms.push_back(word);
    std::vector<std::string> matches;
    for (const auto& name : names) {
        auto key = lower(name);
        auto text = key + " " + lower(registry.at(name).description);
        if (terms.size() == 1 && terms.front() == key)
            matches.insert(matches.begin(), name);
        else if (std::all_of(terms.begin(), terms.end(),
                             [&](auto& term) { return text.find(term) != text.npos; }))
            matches.push_back(name);
    }
    Json result = {{"matches", Json::array()}};
    const auto end = std::min(offset + 4, matches.size());
    for (size_t i = offset; i < end; ++i)
        result["matches"].push_back(specification(registry.at(matches[i])));
    if (end < matches.size()) {
        if (pages.size() == 16)
            pages.pop_front();
        pages.push_back({std::to_string(Session::allocate()), std::move(query), std::move(names), end});
        result["next_cursor"] = pages.back().cursor;
    }
    return {result.dump()};
}
ToolResult Runtime::local(const Request& r) {
    auto j = Json::parse(r.arguments);
    if (r.name == "activate_skill")
        return {activate(j.at("name"))};
    if (r.name == "skill_resource") {
        auto name = j.at("name").get<std::string>();
        if (!activeSkills.count(name))
            throw std::invalid_argument("inactive");
        auto root = canonical(skills.at(name).path);
        auto path = canonical(root / j.at("path").get<std::string>());
        auto rel = path.lexically_relative(root);
        if (rel.empty() || *rel.begin() == ".." || !is_regular_file(path) || file_size(path) > 65536)
            throw std::invalid_argument("Unavailable resource");
        std::ifstream input(path);
        return {std::string(std::istreambuf_iterator<char>(input), {})};
    }
    auto query = j.value("query", "");
    Json result = Json::array();
    if (r.name == "discover_tools")
        return discover(query, j.value("cursor", ""));
    if (r.name == "history_search") {
        auto limit = std::clamp(j.value("limit", 5), 1, 20);
        auto id = j.value("id", uint64_t(0));
        for (size_t i = session.data.generation == Generation::Idle ? session.history.size()
                                                                    : session.turnStart;
             i > 0;) {
            auto& m = session.history[--i];
            if (id && (m.id > id ? m.id - id : id - m.id) > uint64_t(limit / 2))
                continue;
            if (m.text.find(query) == std::string::npos)
                continue;
            result.push_back({{"id", m.id},
                              {"role", m.role},
                              {"text", m.text.substr(0, 2048)},
                              {"attachments", m.attachments.size()}});
            if (result.size() == size_t(limit))
                break;
        }
    }
    return {result.dump(-1, ' ', false, Json::error_handler_t::replace)};
}
Operation Session::invoke(std::string name, std::string args) {
    return runtime->schedule(std::move(name), std::move(args), 0, 0);
}
bool Session::approve(Operation id, bool allow) {
    auto i = runtime->jobs.find(id);
    if (i == runtime->jobs.end() || !i->second->waiting || i->second->terminal)
        return false;
    auto& j = *i->second;
    j.waiting = false;
    if (allow && Clock::now() < j.deadline) {
        try {
            runtime->execute(j);
        } catch (...) {
            runtime->complete(j, Status::Failed, {});
        }
    } else
        runtime->complete(j, Status::Denied, {});
    return true;
}
bool Session::cancelOperation(Operation id) {
    auto i = runtime->jobs.find(id);
    if (i == runtime->jobs.end() || i->second->terminal)
        return false;
    runtime->complete(*i->second, Status::Cancelled, {});
    return true;
}
void Runtime::run(std::vector<ToolCall> calls) {
    resultStart = session.history.size();
    remaining = calls.size();
    for (auto& call : calls) {
        Message m{"tool", {}, {}, call.id};
        m.toolName = call.name;
        m.toolStatus = "pending";
        session.store(std::move(m));
    }
    session.services->changed();
    for (size_t i = 0; i < calls.size(); ++i)
        schedule(calls[i].name, calls[i].arguments, session.generation, i);
}
Operation Runtime::schedule(std::string name, std::string args, Operation batch, size_t index,
                            const Request* parent, Operation forced, bool user, size_t historyStart,
                            size_t historyIndex) {
    auto id = forced ? forced : Session::allocate();
    auto it = registry.find(name);
    Tool tool = it == registry.end() ? Tool{} : it->second;
    if (parent)
        name = "action:" + name;
    auto run = parent ? parent->run : session.data.generation == Generation::Idle ? 0 : session.run;
    auto p = std::unique_ptr<Job>(
        new Job{{id, session.id(), name, std::move(args), run, parent ? parent->id : 0}, std::move(tool)});
    auto& job = *p;
    jobs.emplace(id, std::move(p));
    job.batch = batch;
    job.index = index;
    job.user = user;
    job.historyStart = historyStart;
    job.historyIndex = historyIndex;
    job.revision = session.observers.revision();
    job.deadline = Clock::now() + job.tool.decisionTimeout;
    if (it == registry.end() || !available(name) || jobs.size() > 64 ||
        job.request.arguments.size() > 1024 * 1024) {
        complete(job, Status::Denied, {});
        return id;
    }
    try {
        job.checks =
            std::async(std::launch::async, [this, r = job.request, schema = job.tool.schema]() mutable {
                const auto approved = r.parent ? r.arguments : std::string{};
                auto edit = session.observers.evaluate(r, Phase::Edit);
                if (edit == Decision::Deny || (r.parent && approved != r.arguments) ||
                    r.arguments.size() > 1024 * 1024 || !validate(schema, r.arguments))
                    return std::make_pair(Decision::Deny, std::string{});
                auto policy = session.observers.evaluate(r, Phase::Policy);
                if (edit == Decision::RequireApproval && policy == Decision::Allow)
                    policy = edit;
                return std::make_pair(policy, std::move(r.arguments));
            });
    } catch (...) {
        complete(job, Status::Failed, {});
    }
    return id;
}
void Runtime::step(Job& j) {
    try {
        if (!j.task.valid() && (Clock::now() >= j.deadline || j.revision != session.observers.revision())) {
            complete(j, Status::Denied, {});
            return;
        }
        if (j.checks.valid() && j.checks.wait_for(0s) == std::future_status::ready) {
            auto [decision, args] = j.checks.get();
            j.request.arguments = std::move(args);
            if (decision == Decision::Deny)
                complete(j, Status::Denied, {});
            else if (decision == Decision::RequireApproval) {
                j.waiting = true;
                session.notify(Kind::ApprovalRequested, j.request.id, j.request.arguments, nullptr,
                               j.request.name);
            } else
                execute(j);
        }
        if (j.task.valid() && j.task.wait_for(0s) == std::future_status::ready) {
            auto result = j.task.get();
            complete(j, result.failed ? Status::Failed : Status::Completed, std::move(result));
        }
    } catch (...) {
        complete(j, Status::Failed, {});
    }
}
void Runtime::execute(Job& j) {
    if (j.revision != session.observers.revision() || !available(j.request.name)) {
        complete(j, Status::Denied, {});
        return;
    }
    const bool action = j.request.name != j.tool.name;
    if (!action) {
        std::string call;
        if (j.batch) {
            auto& msg = session.history[resultStart + j.index];
            msg.toolStatus = "running";
            call = msg.toolId;
        }
        session.notify(Kind::ToolStarted, j.request.id, call, nullptr, j.tool.name);
    }
    if (j.terminal)
        return;
    if (!action && !j.tool.resource.empty()) {
        auto id = schedule(j.tool.name, j.request.arguments, 0, 0, &j.request);
        complete(j, Status::Completed, {Json{{"action_id", id}, {"status", "accepted"}}.dump()});
        return;
    }
    if (action)
        for (auto& [_, other] : jobs) {
            if (other->task.valid() && other->task.wait_for(0s) != std::future_status::ready &&
                other->tool.resource == j.tool.resource) {
                complete(j, Status::Failed, {"Resource busy", {}, true});
                return;
            }
        }
    if (action)
        session.notify(Kind::ActionStarted, j.request.id, {}, nullptr, j.tool.name);
    if (j.terminal)
        return;
    // Inline device listeners can withdraw consent or change the capture display.
    if (j.revision != session.observers.revision() || !available(j.request.name)) {
        complete(j, Status::Denied, {});
        return;
    }
    if (!j.tool.execute) {
        auto result = local(j.request);
        complete(j, result.failed ? Status::Failed : Status::Completed, std::move(result));
        return;
    }
    j.task = std::async(std::launch::async, [&j] { return j.tool.execute(j.request.arguments, j.cancel); });
}
void Runtime::complete(Job& j, Status status, ToolResult result) {
    if (j.terminal)
        return;
    j.terminal = true;
    j.cancel = true;
    auto id = j.request.id;
    auto name = j.request.name;
    if (status != Status::Completed) {
        result.failed = true;
        if (result.text.empty())
            result.text = status == Status::Denied ? "Tool denied" : "Tool failed";
    }
    session.observers.finish({id, session.id(), name, status, result.text, j.request.run, j.request.parent});
    if (!j.tool.name.empty() && name != j.tool.name) {
        auto kind = status == Status::Completed   ? Kind::ActionCompleted
                    : status == Status::Cancelled ? Kind::ActionCancelled
                                                  : Kind::ActionFailed;
        session.notify(kind, id, {}, nullptr, j.tool.name);
        return;
    }

    if (status == Status::Completed && !builtIn.count(name) && !pinned(name)) {
        retained.erase(std::remove(retained.begin(), retained.end(), name), retained.end());
        retained.push_back(name);
        while (retained.size() > 16) {
            auto it = std::find_if(retained.begin(), retained.end(),
                                   [&](const auto& candidate) { return !pinned(candidate); });
            if (it == retained.end())
                break;
            retained.erase(it);
        }
    }
    const auto kind = result.failed ? Kind::ToolFailed : Kind::ToolCompleted;
    if (j.user) {
        auto& m = session.history[j.historyIndex];
        m.text = std::move(result.text);
        m.attachments = std::move(result.images);
        m.toolStatus = status == Status::Cancelled ? "cancelled" : result.failed ? "failed" : "completed";
        try {
            repository.save(session.history, j.historyStart);
        } catch (...) {
            session.data.error = "Unable to persist user tool result";
        }
        session.userToolPending = false;
        session.data.userToolPending = false;
        session.notify(kind, id, m.toolId, nullptr, name);
        return;
    }
    if (!j.batch) {
        session.notify(kind, id, {}, nullptr, name);
        return;
    }
    if (j.batch != session.generation)
        return;
    auto& m = session.history[resultStart + j.index];
    m.text = std::move(result.text);
    m.attachments = std::move(result.images);
    m.toolStatus = status == Status::Cancelled ? (m.toolStatus == "running" ? "interrupted" : "cancelled")
                   : result.failed             ? "failed"
                                               : "completed";
    session.notify(kind, id, m.toolId, nullptr, name);
    if (remaining && --remaining == 0)
        session.ask();
}
} // namespace agent

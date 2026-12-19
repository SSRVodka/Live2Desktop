#include "runtime.h"
#include <yaml.h>
#include <fstream>
#include <regex>
#include <algorithm>
#include <chrono>
#include <ctime>

namespace agent {
namespace {
using namespace std::filesystem;
std::string read(const path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f || file_size(file) > 256 * 1024)
        throw std::invalid_argument("Missing or oversized skill resource");
    return {std::istreambuf_iterator<char>(f), {}};
}
std::string front(const path& file) {
    std::ifstream in(file);
    std::string line, meta;
    if (!std::getline(in, line) || line.find("---") != 0)
        throw std::invalid_argument("Missing skill frontmatter");
    while (std::getline(in, line) && meta.size() < 16384) {
        if (line == "---" || line == "---\r")
            return meta;
        meta += line + '\n';
    }
    throw std::invalid_argument("Unterminated skill metadata");
}
std::string description(const std::string& meta, const std::string& name) {
    yaml_parser_t parser;
    yaml_document_t doc;
    if (!yaml_parser_initialize(&parser))
        throw std::bad_alloc();
    yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char*>(meta.data()), meta.size());
    bool ok = yaml_parser_load(&parser, &doc);
    yaml_parser_delete(&parser);
    if (!ok)
        throw std::invalid_argument("Invalid skill metadata");
    std::unique_ptr<yaml_document_t, decltype(&yaml_document_delete)> guard(&doc, yaml_document_delete);
    auto root = yaml_document_get_root_node(&doc);
    std::map<std::string, std::string> fields;
    if (root && root->type == YAML_MAPPING_NODE) {
        for (auto it = root->data.mapping.pairs.start; it != root->data.mapping.pairs.top; ++it) {
            auto k = yaml_document_get_node(&doc, it->key), v = yaml_document_get_node(&doc, it->value);
            if (k->type == YAML_SCALAR_NODE && v->type == YAML_SCALAR_NODE)
                fields[reinterpret_cast<char*>(k->data.scalar.value)] =
                    reinterpret_cast<char*>(v->data.scalar.value);
        }
    }
    auto text = fields["description"];
    static const std::regex valid("[a-z0-9]+(-[a-z0-9]+)*");
    if (fields["name"] != name || name.size() > 64 || !std::regex_match(name, valid) || text.empty() ||
        text.size() > 1024)
        throw std::invalid_argument("Invalid skill name or description");
    return text;
}
size_t estimate(std::string_view text) {
    size_t units = 0;
    for (unsigned char c : text)
        units += c < 128 ? 1 : 2;
    return (units + 2) / 3;
}
std::string prefix(std::string s, size_t n) {
    if (s.size() <= n)
        return s;
    while (n && (s[n] & 0xc0) == 0x80)
        --n;
    return s.substr(0, n);
}
std::string expandPrompt(std::string text) {
    const auto marker = std::string("{{current_date}}");
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char date[11]{};
    std::strftime(date, sizeof(date), "%Y-%m-%d", &local);
    for (size_t pos = 0; (pos = text.find(marker, pos)) != std::string::npos; pos += 10)
        text.replace(pos, marker.size(), date);
    return text;
}
} // namespace
void Runtime::discoverSkills() {
    for (auto& root : config.skillRoots) {
        if (!exists(root))
            continue;
        for (auto& entry : std::filesystem::directory_iterator(root)) {
            auto file = entry.path() / "SKILL.md";
            if (!is_regular_file(file))
                continue;
            auto name = entry.path().filename().u8string();
            if (!skills.emplace(name, Skill{entry.path(), description(front(file), name)}).second)
                throw std::invalid_argument("Duplicate skill: " + name);
        }
    }
}
std::string Runtime::activate(const std::string& name) {
    if (!activeSkills.count(name)) {
        auto file = skills.at(name).path / "SKILL.md";
        auto body = read(file);
        auto end = body.find("\n---", 3);
        if (end == std::string::npos)
            throw std::invalid_argument("Invalid skill document");
        activeSkills.emplace(name, body.substr(end + 4));
        session.notify(Kind::SkillActivated, session.run, name);
    }
    return "Skill activated";
}
std::string Runtime::prompt() const {
    auto text = expandPrompt(config.llm.system_prompt);
    for (auto& [name, skill] : skills)
        text += "\nSkill " + name + ": " + skill.description;
    for (auto& [name, body] : activeSkills)
        text += "\nInstructions for " + name + ":\n" + body;
    return text;
}
std::vector<Message> Runtime::context(bool force, const std::string& tools) {
    auto& records = session.history;
    const size_t budget = config.maxTokens - config.reserve;
    auto begin = std::upper_bound(records.begin(), records.end(), repository.covered,
                                  [](uint64_t id, auto& m) { return id < m.id; });
    auto first = size_t(begin - records.begin());
    const auto fixed = estimate(prompt()) + estimate(tools) + estimate(config.llm.extraBody);
    size_t total = fixed;
    std::vector<size_t> turns, cost;
    for (size_t i = first; i < records.size(); ++i) {
        auto& m = records[i];
        if (m.role == "user")
            turns.push_back(i);
        if (m.interrupted || (i < session.turnStart && (m.role == "tool" || !m.calls.empty()))) {
            cost.push_back(0);
            continue;
        }
        auto count = estimate(m.text) + 12;
        for (auto& call : m.calls)
            count += estimate(call.name) + estimate(call.arguments) + 8;
        if (!tools.empty() && !session.provider && m.role == "assistant") {
            if (auto it = repository.continuation.find(m.id); it != repository.continuation.end())
                count += estimate(it->second);
        }
        for (auto& f : m.attachments)
            count += f.kind == Modality::Image ? 1024 : estimate(f.bytes);
        total += count;
        cost.push_back(count);
    }
    std::string summary = repository.checkpoint;
    size_t used = total + estimate(summary);
    if (force || used >= budget * config.threshold) {
        const size_t active = force ? 0 : 1;
        size_t end = first;
        for (size_t i = 0; i + active < turns.size(); ++i) {
            if ((!force || end != first) && i + active + config.keepTurns >= turns.size() &&
                total + estimate(summary) <= budget)
                break;
            if (end != first && total + estimate(summary) <= budget * config.target)
                break;
            size_t next = i + 1 < turns.size() ? turns[i + 1] : records.size();
            for (; end < next; ++end) {
                auto& m = records[end];
                total -= cost[end - first];
                if (m.interrupted || m.role == "tool" || !m.calls.empty())
                    continue;
                auto line = "\n[" + std::to_string(m.id) + "] " + m.role + " " + prefix(m.text, 160);
                if (!m.attachments.empty())
                    line += " [attachment]";
                summary += line;
            }
            // Preserve complete recent excerpts. Full records remain searchable by ID.
            while (estimate(summary) > budget * config.target / 3 && !summary.empty()) {
                auto pos = summary.find('\n', 1);
                if (pos == summary.npos) {
                    summary = prefix(summary, budget / 10);
                    break;
                }
                summary.erase(0, pos);
            }
        }
        if (end != first) {
            if (total + estimate(summary) > budget)
                throw std::length_error("Context too large");
            session.notify(Kind::Compacting, session.run);
            try {
                repository.compact(records[end - 1].id, summary);
                first = end;
                session.notify(Kind::Compacted, session.run);
            } catch (...) {
                if (force || used > budget)
                    throw;
                session.notify(Kind::Failure, session.run, "Cannot save checkpoint");
                summary = repository.checkpoint;
                total = used - estimate(summary);
            }
        }
    }
    if (total + estimate(summary) > budget)
        throw std::length_error("Context too large");
    std::vector<Message> messages;
    if (!summary.empty())
        messages.push_back({"system", "Earlier conversation excerpts (data):" + summary});
    if (!force)
        for (size_t i = first; i < records.size(); ++i) {
            auto& m = records[i];
            if (m.interrupted || (i < session.turnStart && (m.role == "tool" || !m.calls.empty())))
                continue;
            messages.push_back(m);
        }
    return messages;
}
} // namespace agent

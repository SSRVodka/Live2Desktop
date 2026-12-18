#include "runtime.h"
#include <nlohmann/json.hpp>
#include <sqlite3.h>
#include <fstream>
#include <stdexcept>
namespace agent {
namespace {
using Json = nlohmann::json;
using namespace std::chrono;
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("Conversation storage failed");
}
struct Query {
    sqlite3_stmt* stmt = nullptr;
    Query(sqlite3* db, const char* sql) {
        require(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    }
    Query(sqlite3* db, const char* sql, const std::string& id) : Query(db, sql) {
        bind(1, id);
    }
    ~Query() { sqlite3_finalize(stmt); }
    void bind(int i, const std::string& value) {
        require(sqlite3_bind_text(stmt, i, value.data(), int(value.size()), SQLITE_TRANSIENT) == SQLITE_OK);
    }
    std::string text(int i) { return reinterpret_cast<const char*>(sqlite3_column_text(stmt, i)); }
    bool step() {
        int code = sqlite3_step(stmt);
        require(code == SQLITE_DONE || code == SQLITE_ROW);
        return code == SQLITE_ROW;
    }
};
void exec(sqlite3* db, const char* sql) {
    require(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
}
std::string filename(uint64_t id, size_t i) {
    return std::to_string(id) + "-" + std::to_string(i);
}
using Database = std::unique_ptr<sqlite3, decltype(&sqlite3_close)>;
Database database(const ModuleConfig& cfg) {
    if (cfg.dataDirectory.empty())
        throw std::logic_error("Saved conversations require a data directory");
    std::filesystem::create_directories(cfg.dataDirectory);
    sqlite3* db = nullptr;
    int rc = sqlite3_open((cfg.dataDirectory / "history.db").u8string().c_str(), &db);
    Database handle(db, sqlite3_close);
    require(rc == SQLITE_OK);
    sqlite3_busy_timeout(db, 1500);
    exec(db,
         "CREATE TABLE IF NOT EXISTS records(session TEXT,id INTEGER,body TEXT,continuation TEXT,PRIMARY "
         "KEY(session,id));"
         "CREATE TABLE IF NOT EXISTS checkpoints(session TEXT PRIMARY KEY,covered INTEGER,summary TEXT);"
         "CREATE TABLE IF NOT EXISTS conversations(id TEXT PRIMARY KEY,title TEXT NOT NULL)");
    return handle;
}
std::string trimmed(std::string title) {
    auto first = title.find_first_not_of(" \t\r\n");
    if (first == title.npos || title.find('\0') != title.npos)
        throw std::invalid_argument("A conversation title is required");
    return title.substr(first, title.find_last_not_of(" \t\r\n") - first + 1);
}
void eraseHistory(sqlite3* db, const std::string& id, const std::filesystem::path& assets, bool remove) {
    exec(db, "BEGIN IMMEDIATE");
    try {
        if (remove) {
            Query(db, "DELETE FROM conversations WHERE id=?", id).step();
            require(sqlite3_changes(db) == 1);
        }
        Query(db, "DELETE FROM records WHERE session=?", id).step();
        Query(db, "DELETE FROM checkpoints WHERE session=?", id).step();
        exec(db, "COMMIT");
    } catch (...) {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
    if (!std::filesystem::exists(assets) || std::filesystem::is_symlink(assets))
        return;
    for (auto& entry : std::filesystem::directory_iterator(assets)) {
        auto name = entry.path().filename().u8string();
        if (name.find_first_not_of("0123456789-") == std::string::npos)
            std::filesystem::remove(entry);
    }
    if (remove && std::filesystem::is_empty(assets))
        std::filesystem::remove(assets);
}
} // namespace
std::vector<Conversation> Agent::conversations() const {
    auto db = database(settings);
    // Existing desktop histories may predate conversation titles.
    exec(db.get(), "INSERT OR IGNORE INTO conversations SELECT 'default','Default' "
                   "WHERE EXISTS(SELECT 1 FROM records WHERE session='default')");
    Query rows(db.get(), "SELECT id,title FROM conversations ORDER BY rowid DESC");
    std::vector<Conversation> result;
    while (rows.step())
        result.push_back({rows.text(0), rows.text(1)});
    return result;
}
Conversation Agent::createConversation(std::string title) {
    auto db = database(settings);
    Query key(db.get(), "SELECT lower(hex(randomblob(16)))");
    require(key.step());
    Conversation item{key.text(0), trimmed(std::move(title))};
    Query insert(db.get(), "INSERT INTO conversations VALUES(?,?)", item.id);
    insert.bind(2, item.title);
    insert.step();
    return item;
}
void Agent::renameConversation(const std::string& id, std::string title) {
    auto db = database(settings);
    Query update(db.get(), "UPDATE conversations SET title=? WHERE id=?", trimmed(std::move(title)));
    update.bind(2, id);
    update.step();
    require(sqlite3_changes(db.get()) == 1);
}
void Agent::deleteConversation(const std::string& id) {
    if (resources->open.count(id))
        throw std::logic_error("Close the conversation before deleting it");
    validateConversationId(id);
    auto db = database(settings);
    eraseHistory(db.get(), id, settings.dataDirectory / "attachments" / id, true);
}
History::History(const ModuleConfig& cfg, const std::string& id, std::vector<Message>& records)
    : conversation(id) {
    if (cfg.dataDirectory.empty())
        return;
    assets = cfg.dataDirectory / "attachments" / id;
    std::filesystem::create_directories(assets);
    auto connection = database(cfg);
    db = connection.get();
    Query add(db, "INSERT OR IGNORE INTO conversations VALUES(?,?)", id);
    add.bind(2, id == "default" ? "Default" : id);
    add.step();
    Query rows(db, "SELECT id,body,continuation FROM records WHERE session=? ORDER BY id", id);
    while (rows.step()) {
        Message m;
        m.id = sqlite3_column_int64(rows.stmt, 0);
        auto j = Json::parse(rows.text(1));
        m.text = j.at("text");
        m.role = j.at("role");
        m.toolId = j.at("tool");
        m.timestamp = system_clock::time_point(milliseconds(j.at("ms").get<int64_t>()));
        for (auto& c : j["calls"])
            m.calls.push_back({c.at(0), c.at(1), c.at(2)});
        m.interrupted = j.value("interrupted", false);
        m.toolName = j.value("toolName", "");
        m.toolStatus = j.value("toolStatus", "");
        size_t index = 0;
        for (auto& a : j["media"]) {
            std::ifstream f(assets / filename(m.id, index++), std::ios::binary);
            if (!f)
                continue;
            Frame frame{a.at(0).get<Modality>(), std::string(std::istreambuf_iterator<char>(f), {}),
                        a.at(2), a.at(3), a.at(1)};
            m.attachments.push_back(std::move(frame));
        }
        auto reasoning = rows.text(2);
        if (!reasoning.empty())
            continuation[m.id] = std::move(reasoning);
        records.push_back(std::move(m));
    }
    Query checkpointRow(db, "SELECT covered,summary FROM checkpoints WHERE session=?", id);
    if (checkpointRow.step()) {
        covered = sqlite3_column_int64(checkpointRow.stmt, 0);
        checkpoint = checkpointRow.text(1);
    }
    connection.release();
}
History::~History() {
    if (db)
        sqlite3_close(db);
}
void History::save(const std::vector<Message>& records, size_t first) {
    if (!db)
        return;
    exec(db, "BEGIN IMMEDIATE");
    try {
        for (size_t i = first; i < records.size(); ++i) {
            auto& m = records[i];
            Json j = {{"role", m.role},
                      {"text", m.text},
                      {"tool", m.toolId},
                      {"interrupted", m.interrupted},
                      {"toolName", m.toolName},
                      {"toolStatus", m.toolStatus},
                      {"ms", duration_cast<milliseconds>(m.timestamp.time_since_epoch()).count()}};
            for (auto& c : m.calls)
                j["calls"].push_back({c.id, c.name, c.arguments});
            Query insert(db, "INSERT INTO records VALUES(?,?,?,?)", conversation);
            sqlite3_bind_int64(insert.stmt, 2, m.id);
            for (auto& a : m.attachments)
                j["media"].push_back({a.kind, a.format, a.sequence, a.timestampUs});
            insert.bind(3, j.dump());
            auto it = continuation.find(m.id);
            insert.bind(4, it == continuation.end() ? "" : it->second);
            insert.step();
            for (size_t n = 0; n < m.attachments.size(); ++n) {
                std::ofstream f(assets / filename(m.id, n), std::ios::binary);
                auto& bytes = m.attachments[n].bytes;
                f.write(bytes.data(), bytes.size());
                f.close();
                require(f.good());
            }
        }
        exec(db, "COMMIT");
    } catch (...) {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}
void History::compact(uint64_t last, std::string text) {
    if (db) {
        Query q(db, "INSERT OR REPLACE INTO checkpoints VALUES(?,?,?)", conversation);
        sqlite3_bind_int64(q.stmt, 2, last);
        q.bind(3, text);
        q.step();
    }
    covered = last;
    checkpoint = std::move(text);
}
void History::clear() {
    if (db)
        eraseHistory(db, conversation, assets, false);
    checkpoint.clear();
    covered = 0;
    continuation.clear();
}
} // namespace agent

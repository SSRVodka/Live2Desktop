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
    Query(sqlite3* db, const char* sql, const std::string& id) {
        require(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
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
} // namespace
History::History(const ModuleConfig& cfg, const std::string& id, std::vector<Message>& records)
    : conversation(id) {
    if (!cfg.persist || cfg.dataDirectory.empty())
        return;
    assets = cfg.dataDirectory / "attachments" / id;
    std::filesystem::create_directories(assets);
    try {
        require(sqlite3_open((cfg.dataDirectory / "history.db").string().c_str(), &db) == SQLITE_OK);
        sqlite3_busy_timeout(db, 1500);
        exec(db,
             "CREATE TABLE IF NOT EXISTS records(session TEXT,id INTEGER,body TEXT,continuation TEXT,PRIMARY "
             "KEY(session,id));"
             "CREATE TABLE IF NOT EXISTS checkpoints(session TEXT PRIMARY KEY,covered INTEGER,summary TEXT)");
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
    } catch (...) {
        sqlite3_close(db);
        throw;
    }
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
    if (db) {
        exec(db, "BEGIN IMMEDIATE");
        try {
            Query rows(db, "DELETE FROM records WHERE session=?", conversation);
            rows.step();
            Query checkpoints(db, "DELETE FROM checkpoints WHERE session=?", conversation);
            checkpoints.step();
            exec(db, "COMMIT");
        } catch (...) {
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
        for (auto& entry : std::filesystem::directory_iterator(assets)) {
            auto name = entry.path().filename().string();
            if (name.find_first_not_of("0123456789-") == std::string::npos)
                std::filesystem::remove(entry);
        }
    }
    checkpoint.clear();
    covered = 0;
    continuation.clear();
}
} // namespace agent

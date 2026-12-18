#include "agent/runtime.h"
#include <QJsonArray>
#include <QTimer>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <iostream>
using namespace agent;

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            std::cerr << #expr << " failed at " << __LINE__ << '\n';                                         \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

struct TestAdapter : SessionServices {
    int spoken = 0;
    bool speechEnabled() const override { return true; }
    void speak(Operation, const std::string&) override { ++spoken; }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost));
    QByteArray payload, request;
    bool hold = false;
    QTcpSocket* delayed = nullptr;
    int split = 0;
    QObject::connect(&server, &QTcpServer::newConnection, [&] {
        auto* peer = server.nextPendingConnection();
        QObject::connect(peer, &QTcpSocket::readyRead, peer, [&, peer] {
            if (hold)
                return;
            request += peer->readAll();
            const auto end = request.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            const QByteArray key = "Content-Length: ";
            const int pos = request.indexOf(key) + key.size();
            const int length = request.mid(pos, request.indexOf("\r\n", pos) - pos).toInt();
            if (request.size() < end + 4 + length)
                return;
            const auto start = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                               QByteArray::number(payload.size()) + "\r\n\r\n";
            if (split) {
                delayed = peer;
                peer->write(start + payload.left(split));
                return;
            }
            peer->write(start + payload.left(17));
            QTimer::singleShot(10, peer, [&, peer] {
                peer->write(payload.mid(17));
                peer->disconnectFromHost();
            });
        });
    });

    LLMConfig config;
    config.stream = false;
    config.system_prompt = "Answer briefly.";
    config.extraBody = R"({"reasoning_effort":"low","options":{"budget":128}})";
    auto checkBody = [&] {
        const auto body = QJsonDocument::fromJson(request.mid(request.indexOf("\r\n\r\n") + 4)).object();
        const auto first = body["messages"].toArray().first().toObject();
        return !body.contains("extra_body") && body["reasoning_effort"] == "low" &&
               body["options"].toObject()["budget"].toInt() == 128 &&
               body["stream"].toBool() == config.stream && first["role"] == "system" &&
               first["content"] == "Answer briefly.";
    };
    config.endpoint = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/v1/chat/completions";
    TestAdapter io;
    ModuleConfig options;
    options.llm = config;
    Agent first(options);
    auto single = first.openSession("test", &io);
    auto ready = [&](Session& s) {
        return QTest::qWaitFor(
            [&] {
                s.poll();
                return s.state().ready();
            },
            2000);
    };
    payload = R"({"choices":[{"message":{"content":"hello"}}]})";
    CHECK(single->submit("question") && ready(*single));
    CHECK(single->state().history.size() == 2 && single->state().history.back().text == "hello" &&
          io.spoken == 1);
    CHECK(request.contains("question") && checkBody());

    config.stream = true;
    config.timeoutMs = 750;
    options.llm = config;
    Agent runtime(options);
    auto streaming = runtime.openSession("test", &io);
    auto& session = *streaming;
    auto& state = session.state();
    CHECK(session.addTool({"search", "Find notes", R"({"type":"object"})",
                           [](auto&, auto&) { return ToolResult{"test-result"}; }}));
    request.clear();
    payload = "data: {\"choices\":[{\"delta\":{\"content\":\"one\"}}]}\r\n\r\n"
              "data: {\"choices\":[{\"delta\":{\"content\":\"two\"}}]}";
    CHECK(session.submit("again") && ready(session));
    CHECK(checkBody());
    CHECK(state.history.back().text == "onetwo" && request.contains("again") && io.spoken == 2);
    request.clear();
    payload =
        R"(data: {"choices":[{"delta":{"reasoning_content":"private-state","tool_calls":[{"index":0,"id":"t","function":{"name":"search","arguments":"{"}}]}}]}

data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"}"}}]}}]}

data: [DONE]

)";
    CHECK(session.submit("tool"));
    CHECK(QTest::qWaitFor(
        [&] {
            session.poll();
            return state.generation == Generation::Tools;
        },
        2000));
    CHECK(state.history.back().toolId == "t");
    request.clear();
    payload = "data: {\"choices\":[{\"delta\":{\"content\":\"complete\"}}]}\n\n";
    CHECK(ready(session) && request.contains("test-result") && request.contains("tool_call_id") &&
          request.contains("private-state"));
    CHECK(io.spoken == 3 && state.history.back().text == "complete");
    const auto count = state.history.size();
    for (auto body : {"data: [DONE]\n\n", "data: bad-json\n\n"}) {
        request.clear();
        payload = body;
        CHECK(session.submit("invalid") && ready(session));
        CHECK(!request.contains("private-state") && !request.contains("test-result"));
        CHECK(!state.error.empty() && state.history.size() == count && io.spoken == 3);
    }
    // A complete sentence must reach speech while the HTTP response is still open.
    request.clear();
    options.search = false;
    auto phrases = Agent(options).openSession("early", &io);
    payload = "data: {\"choices\":[{\"delta\":{\"content\":\"First sentence.\"}}]}\n\n";
    split = payload.size();
    payload += "data: {\"choices\":[{\"delta\":{\"content\":\" Last sentence.\"}}]}\n\n";
    CHECK(phrases->submit("speak early"));
    CHECK(QTest::qWaitFor(
        [&] {
            phrases->poll();
            return io.spoken == 4;
        },
        500));
    CHECK(delayed && !phrases->state().ready());
    delayed->write(payload.mid(split));
    delayed->disconnectFromHost();
    split = 0;
    CHECK(ready(*phrases) && io.spoken == 5);
    hold = true;
    CHECK(session.submit("timeout") && ready(session) && state.error == "Request timed out");
    CHECK(session.submit("exit"));
    QTest::qWait(30);
    session.cancel();
    return 0;
}

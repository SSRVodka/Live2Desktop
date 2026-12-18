#include "modules/chat/openai_client.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <iostream>
using namespace interaction;

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            std::cerr << #expr << " failed at " << __LINE__ << '\n';                                         \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

struct TestAdapter : SessionServices, IAgentBackend {
    Session session{*this, *this};
    std::unique_ptr<Chat::Client> client;
    int spoken = 0;
    std::vector<ToolCall> calls;
    Operation tools = 0;
    void request(Operation id, const std::vector<Message>& messages) override {
        client->request(id, messages);
    }
    void cancelRequest() override { client->cancel(); }
    bool speechEnabled() const override { return true; }
    void changed() override {}
    void runTools(Operation id, std::vector<ToolCall> batch) override {
        calls = std::move(batch);
        tools = id;
    }
    void record(Operation) override {}
    void transcribe(Operation) override {}
    void speak(Operation, const std::string&) override { ++spoken; }
    void stopSpeech() override {}
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost));
    QByteArray payload, request;
    bool hold = false;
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
    auto& session = io.session;
    const auto& state = session.state();
    auto ready = [&] { return QTest::qWaitFor([&] { return state.ready(); }, 2000); };
    io.client = std::make_unique<Chat::Client>(session, config);
    payload = R"({"choices":[{"message":{"content":"hello"}}]})";
    CHECK(session.submit("question") && ready());
    CHECK(state.history.size() == 2 && state.history.back().text == "hello" && io.spoken == 1);
    CHECK(request.contains("question") && checkBody());

    config.stream = true;
    io.client = std::make_unique<Chat::Client>(session, config, QJsonArray(), 500);
    request.clear();
    payload = "data: {\"choices\":[{\"delta\":{\"content\":\"one\"}}]}\r\n\r\n"
              "data: {\"choices\":[{\"delta\":{\"content\":\"two\"}}]}";
    CHECK(session.submit("again") && ready());
    CHECK(checkBody());
    CHECK(state.history.back().text == "onetwo" && request.contains("hello") && io.spoken == 2);
    request.clear();
    payload =
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"t","function":{"name":"search","arguments":"{"}}]}}]}

data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"}"}}]}}]}

data: [DONE]

)";
    CHECK(session.submit("tool"));
    CHECK(QTest::qWaitFor([&] { return state.generation == Generation::Tools; }, 2000));
    CHECK(io.calls.size() == 1 && io.calls[0].id == "t" && io.calls[0].arguments == "{}");
    request.clear();
    payload = "data: {\"choices\":[{\"delta\":{\"content\":\"complete\"}}]}\n\n";
    session.toolResults(io.tools, {"test-result"});
    CHECK(ready() && request.contains("test-result") && request.contains("tool_call_id"));
    CHECK(io.spoken == 3 && state.history.back().text == "complete");
    const auto count = state.history.size();
    for (auto body : {"data: [DONE]\n\n", "data: bad-json\n\n"}) {
        request.clear();
        payload = body;
        CHECK(session.submit("invalid") && ready());
        CHECK(!state.error.empty() && state.history.size() == count && io.spoken == 3);
    }
    hold = true;
    CHECK(session.submit("timeout") && ready() && state.error == "Request timed out");
    CHECK(session.submit("exit"));
    QTest::qWait(30);
    io.client.reset();
    return 0;
}

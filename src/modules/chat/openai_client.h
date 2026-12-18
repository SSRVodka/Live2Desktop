#pragma once
#include "core/session.h"
#include "config/module_config.h"
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <map>

namespace Chat {
class Client final : public QObject {
  public:
    Client(Session& session, LLMConfig settings, QJsonArray tools = {}, int timeoutMs = 120000);
    ~Client() override;
    void request(Operation id, const std::vector<Message>& history);
    void cancel();

  private:
    void consume(bool final);
    void parse(const QByteArray& payload);
    void finish();
    Session& session;
    LLMConfig settings;
    QJsonArray tools;
    QNetworkAccessManager network;
    QNetworkReply* pending = nullptr;
    QTimer timeout;
    Operation operation = 0;
    QByteArray buffer;
    std::map<int, ToolCall> calls;
    std::string text;
    bool malformed = false;
};
} // namespace Chat

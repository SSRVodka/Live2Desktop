#pragma once
#include "interaction/session.h"
#include "config/module_config.h"
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <map>

namespace Chat {
class Client final : public QObject {
  public:
    Client(interaction::Session& session, LLMConfig settings, QJsonArray tools = {}, int timeoutMs = 120000);
    ~Client() override;
    void request(interaction::Operation id, const std::vector<interaction::Message>& history);
    void cancel();

  private:
    void consume(bool final);
    void parse(const QByteArray& payload);
    void finish();
    interaction::Session& session;
    LLMConfig settings;
    QJsonArray tools;
    QNetworkAccessManager network;
    QNetworkReply* pending = nullptr;
    QTimer timeout;
    interaction::Operation operation = 0;
    QByteArray buffer;
    std::map<int, interaction::ToolCall> calls;
    std::string text;
    bool malformed = false;
};
} // namespace Chat

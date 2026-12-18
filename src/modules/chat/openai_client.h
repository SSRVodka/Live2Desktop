#pragma once
#include "interaction/openai.h"
#include "config/module_config.h"
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <memory>

namespace Chat {
class Client final : public QObject {
  public:
    Client(interaction::Session& session, LLMConfig settings, QJsonArray tools = {}, int timeoutMs = 120000);
    ~Client() override;
    void request(interaction::Operation id, const std::vector<interaction::Message>& history);
    void cancel();

  private:
    void finish();
    interaction::Session& session;
    LLMConfig settings;
    QJsonArray tools;
    QNetworkAccessManager network;
    QNetworkReply* pending = nullptr;
    QTimer timeout;
    interaction::Operation operation = 0;
    std::shared_ptr<interaction::openai::ChatResponse> response;
    QTimer phrase;
};
} // namespace Chat

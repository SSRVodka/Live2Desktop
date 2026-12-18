#include "modules/chat/openai_client.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <utility>
using namespace interaction;

namespace Chat {
Client::Client(Session& session, LLMConfig settings, QJsonArray tools, int timeoutMs)
    : session(session), settings(std::move(settings)), tools(std::move(tools)) {
    phrase.setInterval(650);
    connect(&phrase, &QTimer::timeout, this, [this] { this->session.flushPhrase(operation); });
    timeout.setInterval(timeoutMs);
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] {
        cancel();
        this->session.fail(operation, "Request timed out");
    });
}

Client::~Client() { cancel(); }

void Client::cancel() {
    phrase.stop();
    timeout.stop();
    if (auto* reply = std::exchange(pending, nullptr)) {
        // abort() can synchronously emit finished().
        disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
}

void Client::request(Operation id, const std::vector<Message>& history) {
    cancel();
    operation = id;
    response = std::make_shared<openai::ChatResponse>(session, id, settings.stream, !tools.isEmpty());
    std::string body;
    try {
        body = openai::chatRequest(
            history, settings.model, settings.system_prompt + (settings.enable_thinking ? " /think" : ""),
            settings.stream,
            tools.isEmpty() ? std::string{}
                            : QJsonDocument(tools).toJson(QJsonDocument::Compact).toStdString());
    } catch (const std::exception&) {
        session.fail(id, "Invalid chat input");
        return;
    }
    QNetworkRequest req(QUrl(QString::fromStdString(settings.endpoint)));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (settings.stream)
        req.setRawHeader("Accept", "text/event-stream");
    if (!settings.api_key.empty())
        req.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(settings.api_key));
    pending = network.post(req, QByteArray::fromStdString(body));
    connect(pending, &QNetworkReply::readyRead, this, [this] {
        if (pending->error() != QNetworkReply::NoError ||
            pending->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
            return;
        timeout.start();
        auto current = response;
        current->feed(pending->readAll().toStdString(), false);
    });
    connect(pending, &QNetworkReply::finished, this, &Client::finish);
    timeout.start();
    if (settings.stream && tools.isEmpty())
        phrase.start();
}
void Client::finish() {
    phrase.stop();
    timeout.stop();
    auto* reply = std::exchange(pending, nullptr);
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError ||
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) {
        session.fail(operation, "Chat request failed");
        return;
    }
    auto current = response;
    current->feed(reply->readAll().toStdString(), true);
}
} // namespace Chat

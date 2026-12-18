#include "modules/chat/openai_client.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <utility>
using namespace interaction;


namespace Chat {
namespace {
QJsonObject encode(const Message& message) {
    QJsonObject item{{"role", QString::fromStdString(message.role)},
                     {"content", QString::fromStdString(message.text)}};
    if (!message.toolId.empty()) item["tool_call_id"] = QString::fromStdString(message.toolId);
    if (!message.calls.empty()) {
        QJsonArray list;
        for (const auto& call : message.calls) {
            QJsonObject function{{"name", QString::fromStdString(call.name)},
                                 {"arguments", QString::fromStdString(call.arguments)}};
            list.append(QJsonObject{
                {"function", function}, {"type", "function"}, {"id", QString::fromStdString(call.id)}});
        }
        item["tool_calls"] = list;
    }
    return item;
}
} // namespace

Client::Client(Session& session, LLMConfig settings, QJsonArray tools, int timeoutMs)
    : session(session), settings(std::move(settings)), tools(std::move(tools)) {
    timeout.setInterval(timeoutMs);
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, this, [this] {
        cancel();
        this->session.fail(operation, "Request timed out");
    });
}

Client::~Client() { cancel(); }

void Client::cancel() {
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
    calls.clear();
    buffer.clear();
    text.clear();
    malformed = false;

    QJsonArray messages;
    const auto prompt = settings.system_prompt + (settings.enable_thinking ? " /think" : " /no_think");
    messages.append(QJsonObject{{"role", "system"}, {"content", QString::fromStdString(prompt)}});
    for (const auto& message : history)
        messages.append(encode(message));
    QJsonObject body{{"model", QString::fromStdString(settings.model)}, {"messages", messages}};
    if (settings.stream) body["stream"] = true;
    if (!tools.empty()) body["tools"] = tools;

    QNetworkRequest req(QUrl(QString::fromStdString(settings.endpoint)));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (settings.stream) req.setRawHeader("Accept", "text/event-stream");
    if (!settings.api_key.empty())
        req.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(settings.api_key));
    pending = network.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(pending, &QNetworkReply::readyRead, this, [this] {
        timeout.start();
        buffer.append(pending->readAll());
        if (settings.stream) consume(false);
    });
    connect(pending, &QNetworkReply::finished, this, &Client::finish);
    timeout.start();
}

void Client::consume(bool final) {
    // The chat completions protocol emits a single JSON payload per data line.
    while (!buffer.isEmpty()) {
        int end = buffer.indexOf('\n');
        if (end < 0 && !final) return;
        if (end < 0) end = buffer.size();
        const auto line = buffer.left(end).trimmed();
        buffer.remove(0, end + 1);
        if (!line.startsWith("data:")) continue;
        const auto payload = line.mid(5).trimmed();
        if (payload != "[DONE]" && !payload.isEmpty()) parse(payload);
    }
}

void Client::parse(const QByteArray& payload) {
    const auto root = QJsonDocument::fromJson(payload).object();
    const auto choices = root["choices"].toArray();
    if (choices.isEmpty()) {
        if (!root.contains("usage")) malformed = true;
        return;
    }
    const auto item = choices.first().toObject()[settings.stream ? "delta" : "message"].toObject();
    auto content = item["content"].toString().toStdString();
    if (settings.stream) {
        if (!content.empty()) session.chunk(operation, std::move(content), tools.isEmpty());
    } else
        text = std::move(content);
    int position = 0;
    for (const auto& value : item["tool_calls"].toArray()) {
        const auto entry = value.toObject();
        if (entry["type"].toString("function") != "function") malformed = true;
        auto& call = calls[entry["index"].toInt(position++)];
        const auto fn = entry["function"].toObject();
        call.id += entry["id"].toString(fn["id"].toString()).toStdString();
        call.name += fn["name"].toString().toStdString();
        const auto args = fn.contains("arguments") ? fn["arguments"] : fn["args"];
        if (args.isString())
            call.arguments += args.toString().toStdString();
        else if (args.isObject())
            call.arguments += QJsonDocument(args.toObject()).toJson(QJsonDocument::Compact).toStdString();
        else if (!args.isUndefined() && !args.isNull())
            malformed = true;
    }
}

void Client::finish() {
    timeout.stop();
    auto* reply = std::exchange(pending, nullptr);
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
        session.fail(operation, reply->errorString().toStdString());
        return;
    }
    buffer.append(reply->readAll());
    if (settings.stream)
        consume(true);
    else
        parse(buffer);

    std::vector<ToolCall> batch;
    for (auto& [index, call] : calls) {
        if (call.name.empty()) malformed = true;
        if (call.id.empty()) call.id = std::to_string(operation) + "-" + std::to_string(index);
        if (call.arguments.empty()) call.arguments = "{}";
        batch.push_back(std::move(call));
    }
    if (malformed)
        session.fail(operation, "Invalid chat response");
    else
        session.reply(operation, std::move(text), std::move(batch));
}
} // namespace Chat

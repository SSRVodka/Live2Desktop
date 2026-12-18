#include "builtinAgent.h"
#include "modules/chat/mcpRuntime.h"
#include "modules/chat/openai_client.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrent/QtConcurrentRun>
using namespace interaction;

BuiltinAgent::BuiltinAgent() : mcp(std::make_unique<McpRuntime>()) {}
void BuiltinAgent::start(Session& session, const ModuleConfig& settings) {
    target = &session;
    workers.setMaxThreadCount(1);
    mcpReady = mcp->start(settings);
    QJsonArray tools;
    for (const auto& tool : mcp->tools()) {
        auto spec = tool.to_json();
        spec["parameters"] = spec["inputSchema"];
        spec.erase("inputSchema");
        const auto function = QJsonDocument::fromJson(QByteArray::fromStdString(spec.dump())).object();
        tools.append(QJsonObject{{"type", "function"}, {"function", function}});
    }
    caps.text = bool(settings.llm);
    caps.image = caps.text && settings.llm.images;
    if (settings.llm)
        chat = std::make_unique<Chat::Client>(session, settings.llm, tools, settings.llm.timeoutMs);
}

BuiltinAgent::~BuiltinAgent() {
    cancelRequest();
    workers.clear();
    workers.waitForDone();
}

void BuiltinAgent::request(Operation id, const std::vector<Message>& messages) {
    chat->request(id, messages);
}

void BuiltinAgent::cancelRequest() {
    activeBatch = 0;
    if (chat)
        chat->cancel();
}

void BuiltinAgent::runTools(Operation id, std::vector<ToolCall> calls) {
    activeBatch = id;
    QtConcurrent::run(&workers, [this, id, calls = std::move(calls)] {
        std::vector<std::string> results;
        std::vector<Frame> pictures;
        for (const auto& call : calls) {
            if (activeBatch != id)
                return;
            try {
                auto result = mcp->call(call.name, call.arguments);
                auto content = QJsonDocument::fromJson(QByteArray::fromStdString(result));
                if (content.isArray()) {
                    QJsonArray parts;
                    for (auto entry : content.array()) {
                        auto part = entry.toObject();
                        if (part["type"] == "image") {
                            auto bytes = QByteArray::fromBase64(part["data"].toString().toLatin1());
                            if (!bytes.isEmpty() && bytes.size() <= 16 * 1024 * 1024)
                                pictures.push_back({Modality::Image, bytes.toStdString(), 0, 0,
                                                    part["mimeType"].toString().toStdString()});
                            parts.append(QJsonObject{{"type", "text"}, {"text", "Image returned"}});
                        } else
                            parts.append(entry);
                    }
                    result = QJsonDocument(parts).toJson(QJsonDocument::Compact).toStdString();
                }
                results.push_back(std::move(result));
            } catch (const std::exception& e) {
                results.push_back("Tool failed: " + std::string(e.what()));
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, id, results = std::move(results), pictures = std::move(pictures)]() mutable {
                target->toolResults(id, std::move(results), std::move(pictures));
            },
            Qt::QueuedConnection);
    });
}

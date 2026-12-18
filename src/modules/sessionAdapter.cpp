#include "modules/sessionAdapter.h"
#include "modules/chat/mcpRuntime.h"
#include "modules/chat/openai_client.h"
#include "modules/audio/audio_handler.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrent/QtConcurrentRun>
using namespace interaction;


SessionAdapter::SessionAdapter(const ModuleConfig& settings)
    : session(*this,*this), mcp(std::make_unique<McpRuntime>()), audio(std::make_unique<AudioHandler>()) {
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
    chat = std::make_unique<Chat::Client>(session, settings.llm, tools);
    audio->configure(settings);
    connect(audio.get(), &AudioHandler::transcribed, this,
            [this](quint64 id, QString text) { session.transcript(id, text.toStdString()); });
    connect(audio.get(), &AudioHandler::failed, this,
            [this](quint64 id, QString error) { session.fail(id, error.toStdString()); });
    connect(audio.get(), &AudioHandler::playing, this, [this](quint64 id, QString path) {
        if (session.playing(id)) emit playbackStarted(path);
    });
    connect(audio.get(), &AudioHandler::stopped, this, [this](quint64 id) {
        if (session.stopped(id)) emit playbackStopped();
    });
}

SessionAdapter::~SessionAdapter() {
    cancelRequest();
    audio->disconnect(this);
    audio->stopSpeech();
    workers.clear();
    workers.waitForDone();
}

void SessionAdapter::request(Operation id, const std::vector<Message>& messages) {
    chat->request(id, messages);
}

void SessionAdapter::cancelRequest() {
    activeBatch = 0;
    chat->cancel();
}

void SessionAdapter::runTools(Operation id, std::vector<ToolCall> calls) {
    activeBatch = id;
    QtConcurrent::run(&workers, [this, id, calls = std::move(calls)] {
        std::vector<std::string> results;
        for (const auto& call : calls) {
            if (activeBatch != id) return;
            try {
                results.push_back(mcp->call(call.name, call.arguments));
            } catch (const std::exception& e) {
                results.push_back("Tool failed: " + std::string(e.what()));
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, id, results = std::move(results)]() mutable {
                session.toolResults(id, std::move(results));
            },
            Qt::QueuedConnection);
    });
}

void SessionAdapter::record(Operation id) { audio->record(id); }
void SessionAdapter::transcribe(Operation id) { audio->transcribe(id); }
void SessionAdapter::speak(Operation id, const std::string& text) {
    audio->speak(id, QString::fromStdString(text));
}
void SessionAdapter::stopSpeech() {
    audio->stopSpeech();
    emit playbackStopped();
}

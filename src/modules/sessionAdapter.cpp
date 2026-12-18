#include "modules/sessionAdapter.h"
#include "modules/chat/mcpRuntime.h"
#include "modules/chat/openai_client.h"
#include "modules/audio/audio_handler.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrent/QtConcurrentRun>
using namespace interaction;

SessionAdapter::SessionAdapter(const ModuleConfig& settings)
    : session(*this, *this), mcp(std::make_unique<McpRuntime>()) {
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
    caps.automaticCapture = settings.stt.mode == "realtime" && settings.stt.automatic;
    caps.image = settings.llm.images;
    caps.speech = bool(settings.tts);
    if (settings.llm)
        chat = std::make_unique<Chat::Client>(session, settings.llm, tools, settings.llm.timeoutMs);
    if (!settings.tts && !settings.stt)
        return;
    audio = new AudioHandler(settings.stt, settings.tts);
    audio->moveToThread(&audioThread);
    connect(&audioThread, &QThread::finished, audio, &QObject::deleteLater);
    connect(audio, &AudioHandler::transcribed, this,
            [this](quint64 id, QString text) { session.transcript(id, text.toStdString()); });
    connect(audio, &AudioHandler::partial, this,
            [this](quint64 id, QString text) { session.preview(id, text.toStdString()); });
    connect(audio, &AudioHandler::boundary, this,
            [this](quint64 id, bool started) { session.boundary(id, started); });
    connect(audio, &AudioHandler::failed, this,
            [this](quint64 id, QString error) { session.fail(id, error.toStdString()); });
    connect(audio, &AudioHandler::playing, this, [this](quint64 id) {
        if (session.playing(id))
            sounding = id;
    });
    connect(audio, &AudioHandler::amplitude, this, [this](quint64 id, float value) {
        if (id == sounding)
            emit playbackAmplitude(value);
    });
    connect(audio, &AudioHandler::stopped, this, [this](quint64 id) {
        if (session.stopped(id)) {
            sounding = 0;
            emit playbackStopped();
        }
    });
    audioThread.start();
}

SessionAdapter::~SessionAdapter() {
    cancelRequest();
    if (audio) {
        audio->disconnect(this);
        audioThread.quit();
        audioThread.wait();
    }
    workers.clear();
    workers.waitForDone();
}

void SessionAdapter::request(Operation id, const std::vector<Message>& messages) {
    chat->request(id, messages);
}

void SessionAdapter::cancelRequest() {
    activeBatch = 0;
    if (chat)
        chat->cancel();
}

void SessionAdapter::runTools(Operation id, std::vector<ToolCall> calls) {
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
                session.toolResults(id, std::move(results), std::move(pictures));
            },
            Qt::QueuedConnection);
    });
}

void SessionAdapter::record(Operation id) {
    if (!audio) {
        session.fail(id, "Configure speech recognition first");
        return;
    }
    QMetaObject::invokeMethod(audio, [a = audio, id] { a->record(id); }, Qt::QueuedConnection);
}
void SessionAdapter::transcribe(Operation id) {
    QMetaObject::invokeMethod(audio, [a = audio, id] { a->transcribe(id); }, Qt::QueuedConnection);
}
void SessionAdapter::stopCapture() {
    if (audio)
        QMetaObject::invokeMethod(audio, &AudioHandler::stopCapture, Qt::QueuedConnection);
}
void SessionAdapter::speak(Operation id, const std::string& text) {
    QMetaObject::invokeMethod(
        audio, [a = audio, id, t = QString::fromStdString(text)] { a->speak(id, t); }, Qt::QueuedConnection);
}
void SessionAdapter::finishSpeech(Operation id) {
    QMetaObject::invokeMethod(audio, [a = audio, id] { a->finishSpeech(id); }, Qt::QueuedConnection);
}
void SessionAdapter::stopSpeech() {
    sounding = 0;
    if (audio)
        QMetaObject::invokeMethod(audio, &AudioHandler::stopSpeech, Qt::QueuedConnection);
    emit playbackStopped();
}

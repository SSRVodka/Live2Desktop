#include "modules/sessionAdapter.h"
#include <QTimer>
#include "agent/logging.h"
#include "utils/logger.h"
using namespace agent;

SessionAdapter::SessionAdapter(const ModuleConfig& settings, ModelProvider* external,
                               std::unique_ptr<AudioDevices> devices)
    : session("default", settings, nullptr, this, external) {
    auto* pump = new QTimer(this);
    connect(pump, &QTimer::timeout, this, [this] { session.poll(); });
    pump->start(12);
    if (settings.eventLevel != EventLevel::Off)
        session.subscribe(EventLog{settings.eventLevel, [](EventLevel level, const std::string& line) {
                                       switch (level) {
                                       case EventLevel::Error: stdLogger.Exception("%s", line.c_str()); break;
                                       case EventLevel::Warn: stdLogger.Warning("%s", line.c_str()); break;
                                       case EventLevel::Info: stdLogger.Info("%s", line.c_str()); break;
                                       case EventLevel::Debug: stdLogger.Debug("%s", line.c_str()); break;
                                       case EventLevel::Off: break;
                                       }
                                   }});
    automatic = settings.stt.mode == "realtime" && settings.stt.automatic;
    synthesis = bool(settings.tts);
    recognition = bool(settings.stt);
#ifndef HAVE_REALTIME
    if (settings.stt.mode == "realtime")
        recognition = false;
#endif
    if (!settings.tts && !settings.stt)
        return;
    audio = new AudioHandler(settings.stt, settings.tts, std::move(devices));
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
    session.cancel();
    if (audio) {
        audio->disconnect(this);
        audioThread.quit();
        audioThread.wait();
    }
}

bool SessionAdapter::toolsReady() const {
    return session.toolsReady();
}

void SessionAdapter::record(Operation id) {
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

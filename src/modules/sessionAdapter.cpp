#include "modules/sessionAdapter.h"
#include "config/paths.h"
#include <QTimer>
#include <algorithm>
#include "agent/logging.h"
#include "utils/logger.h"
using namespace agent;

SessionAdapter::SessionAdapter(const ModuleConfig& settings, ModelProvider* external,
                               std::unique_ptr<AudioDevices> devices)
    : owner(settings), titles(settings.llm), provider(external), logLevel(settings.eventLevel) {
    std::string id = "default";
    if (!settings.dataDirectory.empty()) {
        entries = owner.conversations();
        if (entries.empty()) {
            entries.push_back({id, "Default"});
            titles.expect(entries.front());
        } else {
            auto last = paths::state().value("chat/active").toString().toStdString();
            auto it = std::find_if(entries.begin(), entries.end(), [&](auto& c) { return c.id == last; });
            id = it == entries.end() ? entries.front().id : last;
        }
    }
    current = &open(id);
    current->setServices(this);
    auto* pump = new QTimer(this);
    connect(pump, &QTimer::timeout, this, &SessionAdapter::poll);
    pump->start(12);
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
            [this](quint64 id, QString text) { session().transcript(id, text.toStdString()); });
    connect(audio, &AudioHandler::partial, this,
            [this](quint64 id, QString text) { session().preview(id, text.toStdString()); });
    connect(audio, &AudioHandler::boundary, this,
            [this](quint64 id, bool started) { session().boundary(id, started); });
    connect(audio, &AudioHandler::failed, this,
            [this](quint64 id, QString error) { session().fail(id, error.toStdString()); });
    connect(audio, &AudioHandler::playing, this, [this](quint64 id) {
        if (session().playing(id))
            sounding = id;
    });
    connect(audio, &AudioHandler::amplitude, this, [this](quint64 id, float value) {
        if (id == sounding)
            emit playbackAmplitude(value);
    });
    connect(audio, &AudioHandler::stopped, this, [this](quint64 id) {
        if (session().stopped(id)) {
            sounding = 0;
            emit playbackStopped();
        }
    });
    audioThread.start();
}

SessionAdapter::~SessionAdapter() {
    for (auto& [_, s] : sessions)
        s->cancel();
    sessions.clear();
    if (audio) {
        audio->disconnect(this);
        audioThread.quit();
        audioThread.wait();
    }
}

Session& SessionAdapter::open(const std::string& id) {
    auto it = sessions.find(id);
    if (it != sessions.end())
        return *it->second;
    auto s = owner.openSession(id, nullptr, provider);
    for (const auto& item : entries)
        if (item.id == id)
            titles.watch(*s, item.title);
    if (logLevel != EventLevel::Off)
        s->subscribe(EventLog{logLevel, [](EventLevel level, const std::string& line) {
                                  switch (level) {
                                  case EventLevel::Error:
                                      stdLogger.Exception("%s", line.c_str());
                                      break;
                                  case EventLevel::Warn:
                                      stdLogger.Warning("%s", line.c_str());
                                      break;
                                  case EventLevel::Info:
                                      stdLogger.Info("%s", line.c_str());
                                      break;
                                  case EventLevel::Debug:
                                      stdLogger.Debug("%s", line.c_str());
                                      break;
                                  case EventLevel::Off:
                                      break;
                                  }
                              }});
    return *sessions.emplace(id, std::move(s)).first->second;
}

void SessionAdapter::poll() {
    for (auto it = sessions.begin(); it != sessions.end();) {
        auto& s = *it->second;
        s.poll();
        if (&s != current && s.state().ready()) {
            if (!s.state().error.empty())
                errors[s.id()] = QString::fromStdString(s.state().error);
            it = sessions.erase(it);
            emit conversationsChanged();
        } else
            ++it;
    }
    for (const auto& item : titles.poll()) {
        try {
            rename(item.id, QString::fromStdString(item.title));
        } catch (const std::exception&) {
            stdLogger.Warning("Could not save the generated conversation title");
        }
    }
}

QString SessionAdapter::title() const {
    for (const auto& item : entries)
        if (item.id == current->id())
            return QString::fromStdString(item.title);
    return {};
}

QString SessionAdapter::error() const {
    auto it = errors.find(current->id());
    return it == errors.end() ? QString::fromStdString(current->state().error) : it->second;
}

void SessionAdapter::changed() {
    if (current->state().history.empty())
        titles.discardReply(current->id());
    errors.erase(current->id());
    emit stateChanged();
}

bool SessionAdapter::busy(const std::string& id) const {
    auto it = sessions.find(id);
    return it != sessions.end() && !it->second->state().ready();
}

void SessionAdapter::select(std::string id) {
    if (id == current->id())
        return;
    if (std::none_of(entries.begin(), entries.end(), [&](auto& item) { return item.id == id; }))
        throw std::invalid_argument("Unknown conversation");
    auto& next = open(id);
    current->setServices(nullptr);
    current = &next;
    current->setServices(this);
    paths::state().setValue("chat/active", QString::fromStdString(id));
    emit conversationChanged();
    emit stateChanged();
    emit conversationsChanged();
}

void SessionAdapter::create(const QString& title) {
    auto item = owner.createConversation(title.trimmed().toStdString());
    titles.expect(item);
    entries.insert(entries.begin(), item);
    try {
        select(item.id);
    } catch (...) {
        titles.cancel(item.id);
        entries.erase(entries.begin());
        owner.deleteConversation(item.id);
        throw;
    }
}

void SessionAdapter::rename(const std::string& id, const QString& title) {
    auto text = title.trimmed().toStdString();
    owner.renameConversation(id, text);
    titles.cancel(id);
    for (auto& item : entries)
        if (item.id == id)
            item.title = text;
    emit conversationsChanged();
}

void SessionAdapter::remove(std::string id) {
    if (busy(id))
        throw std::logic_error("Stop the current turn before deleting this conversation.");
    if (id == current->id()) {
        if (entries.size() == 1)
            create(tr("New chat"));
        else
            select(entries.front().id == id ? entries[1].id : entries.front().id);
    }
    sessions.erase(id);
    owner.deleteConversation(id);
    titles.cancel(id);
    errors.erase(id);
    emit conversationDeleted(QString::fromStdString(id));
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](auto& item) { return item.id == id; }),
                  entries.end());
    emit conversationsChanged();
}

bool SessionAdapter::toolsReady() const { return session().toolsReady(); }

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

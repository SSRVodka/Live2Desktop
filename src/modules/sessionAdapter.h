#pragma once
#include "modules/conversationTitles.h"
#include "modules/audio/audio_handler.h"
#include <QObject>
#include <memory>
#include <QThread>

class SessionAdapter final : public QObject, private agent::SessionServices {
    Q_OBJECT

  public:
    // An externally supplied model provider must outlive the adapter.
    explicit SessionAdapter(const ModuleConfig& settings, agent::ModelProvider* external = nullptr,
                            std::unique_ptr<AudioDevices> devices = {});
    ~SessionAdapter() override;
    agent::Session& session() const { return *current; }
    const std::vector<agent::Conversation>& conversations() const { return entries; }
    QString title() const;
    QString error() const;
    bool busy(const std::string& id) const;
    void select(std::string id);
    void create(const QString& title);
    void rename(const std::string& id, const QString& title);
    void remove(std::string id);
    bool acceptsImages() const { return session().capabilities().image; }
    bool acceptsText() const { return session().capabilities().text; }
    bool toolsReady() const;
    bool captureEnabled() const override { return recognition; }
    bool speechEnabled() const override { return synthesis; }
  signals:
    void stateChanged();
    void conversationChanged();
    void conversationsChanged();
    void conversationDeleted(const QString& id);
    void playbackAmplitude(float value);
    void playbackStopped();

  private:
    agent::Agent owner;
    ConversationTitles titles;
    agent::ModelProvider* provider;
    agent::EventLevel logLevel;
    std::vector<agent::Conversation> entries;
    std::map<std::string, std::unique_ptr<agent::Session>> sessions;
    std::map<std::string, QString> errors;
    agent::Session* current = nullptr;
    agent::Session& open(const std::string& id);
    void poll();
    bool recognition = false, synthesis = false, automatic = false;
    bool automaticCapture() const override { return automatic; }
    void changed() override;
    void record(agent::Operation) override;
    void transcribe(agent::Operation) override;
    void speak(agent::Operation, const std::string&) override;
    void stopSpeech() override;
    void finishSpeech(agent::Operation) override;
    void stopCapture() override;
    QThread audioThread;
    AudioHandler* audio = nullptr;
    agent::Operation sounding = 0;
};

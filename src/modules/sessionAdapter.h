#pragma once
#include "interaction/session.h"
#include "config/module_config.h"
#include <QObject>
#include <memory>
#include <QThread>

class BuiltinAgent;
class AudioHandler;

class SessionAdapter final : public QObject, private interaction::SessionServices {
    Q_OBJECT
    std::unique_ptr<BuiltinAgent> builtin;
    interaction::IAgentBackend& backend;

  public:
    // An externally supplied agent must outlive the adapter.
    explicit SessionAdapter(const ModuleConfig& settings, interaction::IAgentBackend* external = nullptr);
    ~SessionAdapter() override;
    interaction::Session session;
    bool acceptsImages() const { return backend.capabilities().image; }
    bool acceptsText() const { return backend.capabilities().text; }
    bool toolsReady() const;
    bool captureEnabled() const override { return recognition; }
    bool speechEnabled() const override { return synthesis; }
  signals:
    void stateChanged();
    void playbackAmplitude(float value);
    void playbackStopped();

  private:
    bool recognition = false, synthesis = false, automatic = false;
    bool automaticCapture() const override { return automatic; }
    void changed() override { emit stateChanged(); }
    void record(interaction::Operation) override;
    void transcribe(interaction::Operation) override;
    void speak(interaction::Operation, const std::string&) override;
    void stopSpeech() override;
    void finishSpeech(interaction::Operation) override;
    void stopCapture() override;
    QThread audioThread;
    AudioHandler* audio = nullptr;
    interaction::Operation sounding = 0;
};

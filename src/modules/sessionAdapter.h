#pragma once
#include "agent/session.h"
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
    agent::Session session;
    bool acceptsImages() const { return session.capabilities().image; }
    bool acceptsText() const { return session.capabilities().text; }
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

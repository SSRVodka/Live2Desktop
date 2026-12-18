#pragma once
#include "interaction/session.h"
#include "config/module_config.h"
#include <QObject>
#include <memory>
#include <atomic>
#include <QThreadPool>
#include <QThread>

namespace Chat {
class Client;
}
class McpRuntime;
class AudioHandler;

// Qt owns I/O. All state transitions happen on the GUI thread in interaction::Session.
class SessionAdapter final : public QObject,
                             private interaction::SessionServices,
                             private interaction::IAgentBackend {
    Q_OBJECT
  public:
    explicit SessionAdapter(const ModuleConfig& settings);
    ~SessionAdapter() override;
    interaction::Session session;
    bool acceptsImages() const { return caps.image; }
    bool toolsReady() const { return mcpReady; }
  signals:
    void stateChanged();
    void playbackAmplitude(float value);
    void playbackStopped();

  private:
    bool synthesis = false, automatic = false;
    bool speechEnabled() const override { return synthesis; }
    bool automaticCapture() const override { return automatic; }
    void changed() override { emit stateChanged(); }
    void request(interaction::Operation, const std::vector<interaction::Message>&) override;
    void cancelRequest() override;
    void runTools(interaction::Operation, std::vector<interaction::ToolCall>) override;
    void record(interaction::Operation) override;
    void transcribe(interaction::Operation) override;
    void speak(interaction::Operation, const std::string&) override;
    void stopSpeech() override;

    std::unique_ptr<McpRuntime> mcp;
    std::unique_ptr<Chat::Client> chat;
    interaction::Capabilities capabilities() const override { return caps; }
    void finishSpeech(interaction::Operation) override;
    void stopCapture() override;
    QThread audioThread;
    AudioHandler* audio = nullptr;
    interaction::Capabilities caps;
    interaction::Operation sounding = 0;
    std::atomic<interaction::Operation> activeBatch{0};
    QThreadPool workers;
    bool mcpReady;
};

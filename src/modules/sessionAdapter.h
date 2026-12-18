#pragma once
#include "core/session.h"
#include "config/module_config.h"
#include <QObject>
#include <memory>
#include <atomic>
#include <QThreadPool>

namespace Chat {
class Client;
}
class McpRuntime;
class AudioHandler;

// Qt owns I/O. All state transitions happen on the GUI thread in Session.
class SessionAdapter final : public QObject, private SessionServices {
    Q_OBJECT
  public:
    explicit SessionAdapter(const ModuleConfig& settings);
    ~SessionAdapter() override;
    Session session;
    bool toolsReady() const { return mcpReady; }
  signals:
    void stateChanged();
    void playbackStarted(QString path);
    void playbackStopped();

  private:
    void changed() override { emit stateChanged(); }
    void request(Operation, const std::vector<Message>&) override;
    void cancelRequest() override;
    void runTools(Operation, std::vector<ToolCall>) override;
    void record(Operation) override;
    void transcribe(Operation) override;
    void speak(Operation, const std::string&) override;
    void stopSpeech() override;

    std::unique_ptr<McpRuntime> mcp;
    std::unique_ptr<Chat::Client> chat;
    std::unique_ptr<AudioHandler> audio;
    std::atomic<Operation> activeBatch{0};
    QThreadPool workers;
    bool mcpReady;
};

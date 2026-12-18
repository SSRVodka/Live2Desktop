#pragma once
#include <QThread>
#include <sv.cpp/sense-voice/include/asr_handler.hpp>

namespace STT {
class Client final : public QObject {
    Q_OBJECT
  public:
    explicit Client(QObject* parent = nullptr);
    ~Client() override;
    void sendWav(quint64 id, ASRHandler::asr_params params);

  signals:
    void replyArrived(quint64 id, bool valid, QString text);

  private:
    QThread worker;
    ASRServer* server;
};
} // namespace STT

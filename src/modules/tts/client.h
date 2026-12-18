#pragma once
#include <QNetworkAccessManager>
#include <QProcess>
#include "utils/consts.h"

namespace TTS {
class Client final : public QObject {
    Q_OBJECT
  public:
    explicit Client(QObject* parent = nullptr) : QObject(parent) {}
    ~Client() override { cancel(); }
    void generateSpeech(quint64 id, const tts_params_t& params, const QString& input, const QString& path);
    void cancel();
  signals:
    void finished(quint64 id, bool success, QString result);

  private:
    QNetworkAccessManager manager;
    QNetworkReply* pending = nullptr;
    QProcess* conversion = nullptr;
};
} // namespace TTS

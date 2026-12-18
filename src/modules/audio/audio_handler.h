#pragma once
#include "config/module_config.h"
#include <QObject>
#include <QString>
class AudioRecorder;
class QMediaPlayer;
namespace STT {
class Client;
}
namespace TTS {
class Client;
}

class AudioHandler final : public QObject {
    Q_OBJECT
  public:
    explicit AudioHandler(QObject* parent = nullptr);
    ~AudioHandler() override;
    void configure(const ModuleConfig& settings);
    void record(quint64 id);
    void transcribe(quint64 id);
    void speak(quint64 id, const QString& text);
    void stopSpeech();

  signals:
    void transcribed(quint64 id, QString text);
    void failed(quint64 id, QString reason);
    void playing(quint64 id, QString file);
    void stopped(quint64 id);

  private:
    void play(quint64 id, const QString& path);
    AudioRecorder* recorder;
    STT::Client* stt;
    TTS::Client* tts;
    QMediaPlayer* player = nullptr;
    TTS::tts_params_t voice;
    std::string model, language;
    quint64 recording = 0;
};

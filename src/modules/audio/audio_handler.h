#pragma once
#include "config/module_config.h"
#include "interaction/audio.h"
#include <QObject>
#include <memory>

// Device methods run on the audio worker. All positions are in output frames.
class AudioDevices {
  public:
    virtual ~AudioDevices() = default;
    virtual interaction::audio::Format microphone() = 0;
    virtual QByteArray read() = 0;
    virtual void stopInput() = 0;
    virtual interaction::audio::Format speaker() = 0;
    virtual size_t write(std::string_view) = 0;
    virtual quint64 position() = 0;
    virtual bool idle() = 0;
    virtual void stopOutput() = 0;
};

class AudioHandler final : public QObject {
    Q_OBJECT
  public:
    explicit AudioHandler(const SpeechConfig& stt, const SpeechConfig& tts,
                          std::unique_ptr<AudioDevices> devices = {});
    ~AudioHandler() override;
    void record(quint64 id);
    void transcribe(quint64 id);
    void stopCapture();
    void speak(quint64 id, const QString& text);
    void finishSpeech(quint64 id);
    void stopSpeech();
  signals:
    void transcribed(quint64 id, QString text);
    void partial(quint64 id, QString text);
    void boundary(quint64 id, bool speaking);
    void failed(quint64 id, QString reason);
    void playing(quint64 id);
    void amplitude(quint64 id, float value);
    void stopped(quint64 id);

  private:
    struct State;
    std::unique_ptr<State> s;
    void capture(bool final);
    void pump();
    void next();
    void upload();
    void live();
    void transcriptMessage(const QByteArray&);
    void inputError(QString);
    void outputError(QString);
};

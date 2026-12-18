#pragma once
#include <QAudioRecorder>
#include <QElapsedTimer>

class AudioRecorder final : public QObject {
    Q_OBJECT
  public:
    explicit AudioRecorder(QObject* parent = nullptr);
    void record();
    QString record_stop();
  signals:
    void failed(QString reason);

  private:
    QAudioRecorder recorder;
    QElapsedTimer duration;
};

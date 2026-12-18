#include "modules/audio/audio_recorder.h"
#include "utils/consts.h"
#include <QDir>
#include <QUrl>
#include <QProcess>
#include <QUuid>

AudioRecorder::AudioRecorder(QObject* parent) : QObject(parent) {
    QAudioEncoderSettings settings;
    settings.setSampleRate(MODEL_CAP_SAMPLE_RATE);
    settings.setChannelCount(MODEL_CAP_CHANNEL);
    settings.setQuality(QMultimedia::NormalQuality);
    recorder.setAudioSettings(settings);
    connect(&recorder, QOverload<QMediaRecorder::Error>::of(&QMediaRecorder::error), this,
            [this](QMediaRecorder::Error) { emit failed(recorder.errorString()); });
}

void AudioRecorder::record() {
    QDir().mkpath(AUDIO_FILE_DIR);
    const auto path =
        QDir(AUDIO_FILE_DIR).absoluteFilePath(QUuid::createUuid().toString(QUuid::Id128) + ".wav");
    if (!recorder.isAvailable() || !recorder.setOutputLocation(QUrl::fromLocalFile(path))) {
        emit failed(tr("Microphone unavailable"));
        return;
    }
    duration.start();
    recorder.record();
}

QString AudioRecorder::record_stop() {
    recorder.stop();
    if (!duration.isValid() || duration.elapsed() < 3000) return {};
    const auto path = recorder.actualLocation().toLocalFile();
    const auto converted = path + ".converted.wav";
    if (path.isEmpty() || QProcess::execute("ffmpeg", {"-loglevel", "error", "-y", "-i", path, "-ar",
                                                       QString::number(MODEL_CAP_SAMPLE_RATE), "-ac", "1",
                                                       "-c:a", MODEL_CAP_CODEC, converted}) != 0)
        return {};
    return converted;
}

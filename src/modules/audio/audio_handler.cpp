#include "modules/audio/audio_handler.h"
#include "modules/audio/audio_recorder.h"
#include "modules/stt/client.h"
#include "modules/tts/client.h"
#include <QMediaPlayer>
#include <QDir>
#include <QUuid>

AudioHandler::AudioHandler(QObject* parent)
    : QObject(parent), recorder(new AudioRecorder(this)), stt(new STT::Client(this)),
      tts(new TTS::Client(this)) {
    connect(stt, &STT::Client::replyArrived, this, [this](quint64 id, bool valid, QString text) {
        if (valid)
            emit transcribed(id, text);
        else
            emit failed(id, tr("Speech recognition failed"));
    });
    connect(recorder, &AudioRecorder::failed, this,
            [this](QString reason) { emit failed(recording, reason); });
    connect(tts, &TTS::Client::finished, this, [this](quint64 id, bool ok, const QString& result) {
        if (ok)
            play(id, result);
        else
            emit failed(id, result);
    });
}

AudioHandler::~AudioHandler() { stopSpeech(); }

void AudioHandler::configure(const ModuleConfig& settings) {
    voice = settings.tts;
    model = settings.model;
    language = settings.language;
}

void AudioHandler::record(quint64 id) {
    recording = id;
    recorder->record();
}

void AudioHandler::transcribe(quint64 id) {
    const QString path = recorder->record_stop();
    if (path.isEmpty() || !fileExists(model)) {
        emit failed(id, tr("Check recording duration and the speech model path."));
        return;
    }
    ASRHandler::asr_params params;
    params.model = model;
    params.language = language;
    params.fname_inp = {path.toStdString()};
    stt->sendWav(id, params);
}

void AudioHandler::speak(quint64 id, const QString& text) {
    QDir().mkpath(AUDIO_GEN_DIR);
    const auto output =
        QDir(AUDIO_GEN_DIR).absoluteFilePath(QUuid::createUuid().toString(QUuid::Id128) + ".wav");
    tts->generateSpeech(id, voice, text, output);
}

void AudioHandler::play(quint64 id, const QString& path) {
    player = new QMediaPlayer(this);
    connect(player, &QMediaPlayer::stateChanged, this, [this, id, path](QMediaPlayer::State state) {
        if (state == QMediaPlayer::PlayingState)
            emit playing(id, path);
        else if (state == QMediaPlayer::StoppedState) {
            stopSpeech();
            emit stopped(id);
        }
    });
    connect(player, QOverload<QMediaPlayer::Error>::of(&QMediaPlayer::error), this,
            [this, id](QMediaPlayer::Error) { emit failed(id, tr("Playback failed")); });
    player->setMedia(QUrl::fromLocalFile(path));
    if (player) player->play();
}

void AudioHandler::stopSpeech() {
    tts->cancel();
    if (!player) return;
    player->disconnect(this);
    player->stop();
    player->deleteLater();
    player = nullptr;
}

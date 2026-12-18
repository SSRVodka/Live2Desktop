#include "audio_handler.h"
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QQueue>
#ifdef HAVE_REALTIME
#include <QWebSocket>
#endif
using namespace interaction::audio;
std::unique_ptr<AudioDevices> systemAudio();
namespace {
QNetworkRequest request(const Endpoint& config) {
    QNetworkRequest r(QUrl(QString::fromStdString(config.endpoint)));
    r.setTransferTimeout(config.timeoutMs);
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    if (!config.api_key.empty())
        r.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(config.api_key));
    return r;
}
QByteArray json(const QJsonObject& object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }
void release(QNetworkReply*& reply) {
    if (!reply)
        return;
    reply->disconnect();
    if (!reply->isFinished())
        reply->abort();
    reply->deleteLater();
    reply = nullptr;
}
} // namespace
struct AudioHandler::State {
    SpeechConfig stt, tts;
    std::unique_ptr<AudioDevices> devices;
    QNetworkAccessManager* net;
    QTimer *capture, *playback, *deadline;
    quint64 recording = 0, speech = 0;
    QNetworkReply *upload = nullptr, *download = nullptr;
    QByteArray recordingData, response;
    QString preview, item;
    bool connected = false, final = false, active = false, ended = false, hasSamples = false;
    std::optional<Converter> encoder, decoder;
    Format target, output;
    std::optional<PlaybackBuffer> queue;
    QQueue<QString> segments;
#ifdef HAVE_REALTIME
    QWebSocket* socket = nullptr;
#endif
};
AudioHandler::AudioHandler(const SpeechConfig& stt, const SpeechConfig& tts,
                           std::unique_ptr<AudioDevices> devices)
    : s(std::make_unique<State>()) {
    s->stt = stt;
    s->tts = tts;
    s->devices = devices ? std::move(devices) : systemAudio();
    s->net = new QNetworkAccessManager(this);
    s->capture = new QTimer(this);
    s->playback = new QTimer(this);
    s->deadline = new QTimer(this);
    s->deadline->setSingleShot(true);
    connect(s->capture, &QTimer::timeout, this, [this] { capture(false); });
    connect(s->deadline, &QTimer::timeout, this, [this] { inputError("Transcription timed out"); });
    connect(s->playback, &QTimer::timeout, this, &AudioHandler::pump);
}
AudioHandler::~AudioHandler() {
    stopCapture();
    stopSpeech();
}
void AudioHandler::inputError(QString reason) {
    auto id = s->recording;
    stopCapture();
    if (id)
        emit failed(id, reason);
}
void AudioHandler::stopCapture() {
    s->recording = 0;
    s->capture->stop();
    s->deadline->stop();
    s->devices->stopInput();
    release(s->upload);
#ifdef HAVE_REALTIME
    if (s->socket) {
        s->socket->disconnect();
        s->socket->abort();
        s->socket->deleteLater();
        s->socket = nullptr;
    }
#endif
    s->encoder.reset();
    s->recordingData.clear();
    s->response.clear();
    s->preview.clear();
    s->item.clear();
    s->connected = false;
    s->final = false;
}
void AudioHandler::record(quint64 id) {
    stopSpeech();
    stopCapture();
    s->recording = id;
    if (!s->stt) {
        inputError("Configure speech recognition first");
        return;
    }
    try {
        s->target = {s->stt.mode == "realtime" ? 24000u : 16000u};
        s->encoder.emplace(s->target, s->devices->microphone());
        s->capture->start(20);
        if (s->stt.mode == "realtime")
            live();
    } catch (const std::exception& e) {
        inputError(e.what());
    }
}
void AudioHandler::capture(bool final) {
    if (!s->encoder)
        return;
    try {
        auto bytes = s->devices->read();
        s->recordingData +=
            QByteArray::fromStdString(s->encoder->feed({bytes.constData(), size_t(bytes.size())}, final));
        if (s->recordingData.size() > 16 * 1024 * 1024) {
            inputError("Recording too long");
            return;
        }
        if (final) {
            s->capture->stop();
            s->devices->stopInput();
            s->encoder.reset();
            s->final = true;
            s->deadline->start(s->stt.timeoutMs);
        }
        if (s->stt.mode == "realtime") {
            if (s->connected)
                upload();
        } else if (final)
            upload();
    } catch (const std::exception& e) {
        inputError(e.what());
    }
}
void AudioHandler::transcribe(quint64 id) {
    if (id == s->recording)
        capture(true);
}
void AudioHandler::upload() {
#ifdef HAVE_REALTIME
    if (s->socket) {
        if (s->socket->bytesToWrite() > 1024 * 1024) {
            inputError("Transcription stream stalled");
            return;
        }
        if (!s->recordingData.isEmpty()) {
            s->socket->sendTextMessage(json({{"type", "input_audio_buffer.append"},
                                             {"audio", QString::fromLatin1(s->recordingData.toBase64())}}));
            s->recordingData.clear();
        }
        if (s->final && !s->stt.automatic)
            s->socket->sendTextMessage(json({{"type", "input_audio_buffer.commit"}}));
        return;
    }
#endif
    if (s->recordingData.isEmpty()) {
        inputError("Empty recording");
        return;
    }
    auto wave = wav(s->target, {s->recordingData.constData(), size_t(s->recordingData.size())});
    s->recordingData.clear();
    auto* form = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    auto part = [&](QString name, QByteArray data, bool file = false) {
        QHttpPart item;
        auto value = "form-data; name=\"" + name + "\"";
        if (file) {
            value += "; filename=\"speech.wav\"";
            item.setHeader(QNetworkRequest::ContentTypeHeader, "audio/wav");
        }
        item.setHeader(QNetworkRequest::ContentDispositionHeader, value);
        item.setBody(data);
        form->append(item);
    };
    part("file", QByteArray::fromStdString(wave), true);
    part("model", QByteArray::fromStdString(s->stt.model));
    if (!s->stt.language.empty())
        part("language", QByteArray::fromStdString(s->stt.language));
    if (s->stt.mode == "sse")
        part("stream", "true");
    auto* reply = s->upload = s->net->post(request(s->stt), form);
    form->setParent(reply);
    auto consume = [this, reply] {
        s->response += reply->readAll();
        if (s->response.size() > 1024 * 1024) {
            inputError("Transcript too large");
            return;
        }
        if (s->stt.mode != "sse")
            return;
        while (s->upload) {
            int end = s->response.indexOf('\n');
            if (end < 0)
                break;
            auto line = s->response.left(end).trimmed();
            s->response.remove(0, end + 1);
            if (line.startsWith("data:"))
                transcriptMessage(line.mid(5).trimmed());
        }
    };
    connect(reply, &QNetworkReply::readyRead, this, consume);
    connect(reply, &QNetworkReply::finished, this, [this, reply, consume] {
        if (reply->error() != QNetworkReply::NoError) {
            inputError("Transcription request failed");
            return;
        }
        consume();
        if (!s->upload)
            return;
        if (s->stt.mode == "sse") {
            inputError("Missing final transcript");
            return;
        }
        transcriptMessage(s->response);
    });
}
void AudioHandler::live() {
#ifdef HAVE_REALTIME
    auto* ws = s->socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    s->deadline->start(s->stt.timeoutMs);
    connect(ws, &QWebSocket::connected, this, [this, ws] {
        QJsonObject tx{{"model", QString::fromStdString(s->stt.model)}};
        if (!s->stt.language.empty())
            tx["language"] = QString::fromStdString(s->stt.language);
        QJsonObject input{{"format", QJsonObject{{"type", "audio/pcm"}, {"rate", 24000}}},
                          {"transcription", tx},
                          {"turn_detection", QJsonValue::Null}};
        if (s->stt.automatic)
            input["turn_detection"] = QJsonObject{{"type", "server_vad"}};
        QJsonObject config{{"type", "transcription"}, {"audio", QJsonObject{{"input", input}}}};
        ws->sendTextMessage(json({{"type", "session.update"}, {"session", config}}));
    });
    connect(ws, &QWebSocket::textMessageReceived, this,
            [this](QString message) { transcriptMessage(message.toUtf8()); });
    connect(ws, &QWebSocket::disconnected, this, [this] { inputError("Transcription disconnected"); });
    ws->open(request(s->stt));
#else
    inputError("Realtime requires the Qt 5 WebSockets module");
#endif
}
void AudioHandler::transcriptMessage(const QByteArray& bytes) {
    auto obj = QJsonDocument::fromJson(bytes).object();
    auto type = obj["type"].toString();
    if (type == "error" || type.endsWith(".failed") || obj.isEmpty()) {
        inputError("Invalid transcription response");
        return;
    }
    auto id = s->recording;
    if (type == "session.updated") {
        if (!s->final)
            s->deadline->stop();
        s->connected = true;
        upload();
        return;
    }
    if (type == "input_audio_buffer.speech_started") {
        emit boundary(id, true);
        return;
    }
    if (type == "input_audio_buffer.speech_stopped") {
        emit boundary(id, false);
        if (s->stt.automatic && !s->final) {
            s->capture->stop();
            s->devices->stopInput();
            s->encoder.reset();
            s->final = true;
            s->deadline->start(s->stt.timeoutMs);
        }
        return;
    }
    if (type == "input_audio_buffer.committed")
        s->item = obj["item_id"].toString();
    if (!s->item.isEmpty() && obj.contains("item_id") && obj["item_id"].toString() != s->item)
        return;
    if (type == "transcript.text.delta" || type == "conversation.item.input_audio_transcription.delta") {
        s->preview += obj["delta"].toString();
        emit partial(id, s->preview);
        return;
    }
    bool complete = type == "conversation.item.input_audio_transcription.completed";
    if (!complete && type != "transcript.text.done" && !type.isEmpty())
        return;
    auto text = obj[complete ? "transcript" : "text"];
    if (!text.isString()) {
        inputError("Missing transcript");
        return;
    }
    stopCapture();
    emit transcribed(id, text.toString());
}

void AudioHandler::speak(quint64 id, const QString& text) {
    if (!s->speech) {
        s->speech = id;
        if (!s->tts) {
            outputError("Configure speech synthesis first");
            return;
        }
        try {
            s->output = s->devices->speaker();
            s->queue.emplace(s->output);
        } catch (const std::exception& e) {
            outputError(e.what());
            return;
        }
        s->playback->start(10);
    }
    if (id != s->speech)
        return;
    if (s->segments.size() >= 64) {
        outputError("Speech queue full");
        return;
    }
    s->segments.enqueue(text);
    next();
}
void AudioHandler::finishSpeech(quint64 id) {
    if (s->speech == id)
        s->ended = true;
}
void AudioHandler::next() {
    if (s->download || s->segments.empty() || s->queue->available() < 24576)
        return;
    auto r = request(s->tts);
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    const bool raw = s->tts.mode == "pcm";
    QJsonObject body{{"input", s->segments.dequeue()},
                     {"model", QString::fromStdString(s->tts.model)},
                     {"voice", QString::fromStdString(s->tts.voice)},
                     {"response_format", raw ? "pcm" : "wav"}};
    s->decoder.emplace(s->output, raw ? std::optional<Format>(Format{24000}) : std::nullopt);
    s->hasSamples = false;
    s->download = s->net->post(r, json(body));
    s->download->setReadBufferSize(65536);
}
void AudioHandler::pump() {
    if (!s->speech)
        return;
    try {
        auto* reply = s->download;
        if (reply && reply->error() != QNetworkReply::NoError) {
            outputError("Speech request failed");
            return;
        }
        // Even the largest supported rate/channel expansion fits the reserved capacity.
        while (reply && s->queue->available() >= 24576 && (reply->bytesAvailable() || reply->isFinished())) {
            auto bytes = reply->read(256);
            bool final = reply->isFinished() && !reply->bytesAvailable();
            auto pcm = s->decoder->feed({bytes.constData(), size_t(bytes.size())}, final);
            if (!pcm.empty())
                s->hasSamples = true;
            if (!s->queue->append(pcm)) {
                outputError("Playback overflow");
                return;
            }
            if (final) {
                if (!s->hasSamples) {
                    outputError("Empty speech response");
                    return;
                }
                release(s->download);
                s->decoder.reset();
                break;
            }
        }
        next();
        auto pending = s->queue->pending();
        if (!pending.empty()) {
            size_t sent = s->devices->write(pending);
            s->queue->sent(sent);
            if (sent && !s->active) {
                s->active = true;
                emit playing(s->speech);
            }
        }
        if (s->active) {
            auto value = s->queue->played(s->devices->position());
            emit amplitude(s->speech, value.value_or(0));
        }
        if (s->ended && !s->download && s->segments.empty() && s->queue->pending().empty() &&
            s->devices->idle()) {
            auto id = s->speech;
            stopSpeech();
            emit stopped(id);
        }
    } catch (const std::exception& e) {
        outputError(e.what());
    }
}
void AudioHandler::stopSpeech() {
    s->speech = 0;
    s->playback->stop();
    s->devices->stopOutput();
    release(s->download);
    s->decoder.reset();
    s->segments.clear();
    s->queue.reset();
    s->ended = s->active = false;
}
void AudioHandler::outputError(QString reason) {
    auto id = s->speech;
    stopSpeech();
    if (id)
        emit failed(id, reason);
}

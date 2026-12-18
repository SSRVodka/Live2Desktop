#include <QPointer>
#include "modules/audio/audio_handler.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>
#ifdef HAVE_REALTIME
#include <QWebSocketServer>
#include <QWebSocket>
#endif
using namespace interaction::audio;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            qCritical() << __LINE__ << #x;                                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
struct Devices : AudioDevices {
    QByteArray sound;
    bool started = false, stall = false;
    Format microphone() override { return {48000, 2}; }
    QByteArray read() override { return QByteArray(4800, 'a'); }
    void stopInput() override {}
    Format speaker() override { return {48000, 2}; }
    size_t write(std::string_view data) override {
        if (stall)
            return 0;
        sound.append(data.data(), int(data.size()));
        started = true;
        return data.size();
    }
    quint64 position() override { return sound.size() / 4; }
    bool idle() override { return true; }
    void stopOutput() override { started = false; }
};
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost));
    QByteArray payload, received;
    int cut = 0;
    QPointer<QTcpSocket> delayed;
    QObject::connect(&server, &QTcpServer::newConnection, [&] {
        auto* socket = server.nextPendingConnection();
        received.clear();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            received += socket->readAll();
            int end = received.indexOf("\r\n\r\n");
            if (end < 0)
                return;
            int pos = received.indexOf("Content-Length: ") + 16;
            int length = received.mid(pos, received.indexOf("\r\n", pos) - pos).toInt();
            if (received.size() < end + 4 + length)
                return;
            if (received.contains("\"second\""))
                payload = QByteArray::fromStdString(wav({24000}, std::string(4000, 'D')));
            socket->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                          QByteArray::number(payload.size()) + "\r\n\r\n");
            if (cut) {
                socket->write(payload.left(cut));
                delayed = socket;
            } else {
                socket->write(payload);
                socket->disconnectFromHost();
            }
        });
    });
    SpeechConfig stt, tts;
    stt.endpoint = tts.endpoint = "http://127.0.0.1:" + std::to_string(server.serverPort());
    stt.model = tts.model = "test";
    tts.voice = "demo";
    tts.mode = "stream_wav";
    int failures = 0, finals = 0, partials = 0;
    QElapsedTimer timer;
    for (auto mode : {"recording", "sse"}) {
        stt.mode = mode;
        payload = stt.mode == "sse" ? "data: {\"type\":\"transcript.text.delta\",\"delta\":\"y\"}\n\ndata: "
                                      "{\"type\":\"transcript.text.done\",\"text\":\"yes\"}\n\n"
                                    : "{\"text\":\"yes\"}";
        AudioHandler audio(stt, tts, std::make_unique<Devices>());
        QObject::connect(&audio, &AudioHandler::failed, [&] { ++failures; });
        QObject::connect(&audio, &AudioHandler::partial, [&] { ++partials; });
        QObject::connect(&audio, &AudioHandler::transcribed, [&](quint64 id, QString text) {
            if (text == "yes") {
                qInfo() << mode << (id == 1 ? "cold" : "warm") << timer.nsecsElapsed() / 1000
                        << "us to transcript";
                ++finals;
            }
        });
        for (int id : {1, 2}) {
            int before = finals;
            audio.record(id);
            timer.start();
            audio.transcribe(id);
            CHECK(QTest::qWaitFor([&] { return before != finals; }, 2000));
        }
        CHECK(received.contains("RIFF") && received.contains("speech.wav") && failures == 0);
    }
    CHECK(partials == 2 && finals == 4);

    auto devices = std::make_unique<Devices>();
    auto* sink = devices.get();
    AudioHandler audio(stt, tts, std::move(devices));
    int drained = 0;
    QObject::connect(&audio, &AudioHandler::playing, [&](quint64 id) {
        qInfo() << (id == 2 ? "cold" : "warm") << timer.nsecsElapsed() / 1000 << "us to first write";
    });
    QObject::connect(&audio, &AudioHandler::failed, [&] { ++failures; });
    QObject::connect(&audio, &AudioHandler::stopped, [&] { ++drained; });
    payload = QByteArray::fromStdString(wav({24000}, std::string(16000, 'A')));
    for (int i = 0; i < 2; ++i) {
        cut = 2048;
        delayed.clear();
        sink->sound.clear();
        timer.start();
        audio.speak(2 + i, "first");
        audio.finishSpeech(2 + i);
        CHECK(QTest::qWaitFor([&] { return sink->started; }, 2000));
        CHECK(delayed && drained == i && sink->sound.size() < 64000);
        delayed->write(payload.mid(cut));
        delayed->disconnectFromHost();
        CHECK(QTest::qWaitFor([&] { return drained == i + 1; }, 2000));
        CHECK(sink->sound == QByteArray(64000, 'A') && failures == 0);
    }
    cut = 0;
    sink->sound.clear();
    payload = QByteArray::fromStdString(wav({24000}, std::string(4000, 'B')));
    audio.speak(4, "first");
    audio.speak(4, "second");
    audio.finishSpeech(4);
    CHECK(QTest::qWaitFor([&] { return drained == 3; }, 2000));
    CHECK(sink->sound == QByteArray(16000, 'B') + QByteArray(16000, 'D'));
    sink->stall = true;
    payload = QByteArray::fromStdString(wav({24000}, std::string(400000, 'C')));
    cut = 0;
    audio.speak(5, "blocked");
    audio.finishSpeech(5);
    QTest::qWait(60);
    timer.start();
    audio.stopSpeech();
    qInfo() << "stop" << timer.nsecsElapsed() / 1000 << "us";
    sink->stall = false;
    sink->sound.clear();
    payload = "bad wave";
    audio.speak(6, "bad");
    audio.finishSpeech(6);
    CHECK(QTest::qWaitFor([&] { return failures == 1; }, 2000) && sink->sound.isEmpty());
    audio.speak(6, "stale");
    QTest::qWait(50);
    CHECK(failures == 1 && sink->sound.isEmpty());
    tts.mode = "wav";
    AudioHandler complete({}, tts, std::make_unique<Devices>());
    payload = QByteArray::fromStdString(wav({24000}, std::string(4000, 'A')));
    QObject::connect(&complete, &AudioHandler::stopped, [&] { ++drained; });
    complete.speak(1, "complete");
    complete.finishSpeech(1);
    CHECK(QTest::qWaitFor([&] { return drained == 4; }, 2000));
    tts.mode = "pcm";
    AudioHandler raw({}, tts, std::make_unique<Devices>());
    payload = QByteArray(3200, 0);
    QObject::connect(&raw, &AudioHandler::stopped, [&] { ++drained; });
    raw.speak(7, "raw");
    raw.finishSpeech(7);
    CHECK(QTest::qWaitFor([&] { return drained == 5; }, 2000));
#ifdef HAVE_REALTIME
    QWebSocketServer live("test", QWebSocketServer::NonSecureMode);
    CHECK(live.listen(QHostAddress::LocalHost));
    stt.mode = "realtime";
    stt.endpoint = "ws://127.0.0.1:" + std::to_string(live.serverPort());
    int commits = 0, boundaries = 0;
    QObject::connect(&live, &QWebSocketServer::newConnection, [&] {
        auto* peer = live.nextPendingConnection();
        QObject::connect(peer, &QWebSocket::textMessageReceived, peer, [&, peer](QString text) {
            auto event = QJsonDocument::fromJson(text.toUtf8()).object();
            auto type = event["type"].toString();
            if (type == "session.update")
                peer->sendTextMessage(R"({"type":"session.updated"})");
            if (type == "input_audio_buffer.commit")
                ++commits;
            if (type == "input_audio_buffer.append" && stt.automatic) {
                peer->sendTextMessage(R"({"type":"input_audio_buffer.speech_started"})");
                peer->sendTextMessage(R"({"type":"input_audio_buffer.speech_stopped"})");
            } else if (type != "input_audio_buffer.commit")
                return;
            peer->sendTextMessage(R"({"type":"input_audio_buffer.committed","item_id":"a"})");
            peer->sendTextMessage(
                R"({"type":"conversation.item.input_audio_transcription.completed","item_id":"b","transcript":"stale"})");
            for (int i = 0; i < 2; ++i)
                peer->sendTextMessage(
                    R"({"type":"conversation.item.input_audio_transcription.completed","item_id":"a","transcript":"yes"})");
        });
    });
    for (bool automatic : {false, true}) {
        stt.automatic = automatic;
        AudioHandler session(stt, tts, std::make_unique<Devices>());
        QObject::connect(&session, &AudioHandler::boundary, [&] { ++boundaries; });
        QObject::connect(&session, &AudioHandler::transcribed, [&](quint64, QString text) {
            if (text == "yes")
                ++finals;
        });
        session.record(10);
        if (!automatic)
            session.transcribe(10);
        CHECK(QTest::qWaitFor([&] { return finals == 5 + int(automatic); }, 2000));
    }
    CHECK(commits == 1 && boundaries == 2 && finals == 6);
#endif
}

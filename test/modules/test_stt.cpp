#include "test_stt.h"
#include "modules/audio/audio_recorder.h"
#include <QDir>
#include <QSignalSpy>

constexpr auto model = "models/sv-small-q3_k.gguf";
constexpr auto wav = "test_data/test_format.wav";

void TestSTT::initTestCase() {
    QVERIFY(QDir::setCurrent(QCoreApplication::applicationDirPath()));
    QVERIFY(QFile::exists(model));
    QVERIFY(QFile::exists(wav));
}

void TestSTT::recognize(const std::string& path, bool valid) {
    ASRHandler::asr_params params;
    params.fname_inp = {path};
    params.model = model;
    params.language = "zh";
    QSignalSpy spy(&client, &STT::Client::replyArrived);
    client.sendWav(42, params);
    QVERIFY(spy.wait(10000));
    QCOMPARE(spy.size(), 1);
    QCOMPARE(spy.first()[0].toULongLong(), 42ULL);
    QCOMPARE(spy.first()[1].toBool(), valid);
    QCOMPARE(!spy.first()[2].toString().isEmpty(), valid);
}

void TestSTT::testNoServer() { recognize("invalid.wav", false); }
void TestSTT::testNormal() { recognize(wav, true); }

void TestSTT::testRecorder() {
    AudioRecorder recorder;
    recorder.record();
    QTest::qWait(10000);
    const auto file = recorder.record_stop();
    QVERIFY(!file.isEmpty());
    recognize(file.toStdString(), true);
}

QTEST_MAIN(TestSTT)

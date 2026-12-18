#include "audio_handler.h"
#include <QAudioInput>
#include <QAudioOutput>
#include <stdexcept>
using namespace interaction::audio;
namespace {
QAudioFormat choose(const QAudioDeviceInfo& device, int rate) {
    QAudioFormat f;
    f.setSampleRate(rate);
    f.setChannelCount(1);
    f.setSampleSize(16);
    f.setSampleType(QAudioFormat::SignedInt);
    f.setByteOrder(QAudioFormat::LittleEndian);
    f.setCodec("audio/pcm");
    if (!device.isFormatSupported(f))
        f = device.nearestFormat(f);
    if (!f.isValid() || f.byteOrder() != QAudioFormat::LittleEndian ||
        !((f.sampleSize() == 16 && f.sampleType() == QAudioFormat::SignedInt) ||
          (f.sampleSize() == 32 && f.sampleType() == QAudioFormat::Float)))
        throw std::runtime_error("No compatible audio device");
    return f;
}
Format format(const QAudioFormat& f) {
    return {unsigned(f.sampleRate()), unsigned(f.channelCount()),
            f.sampleSize() == 16 ? Sample::S16 : Sample::F32};
}
class Devices final : public AudioDevices {
    std::unique_ptr<QAudioInput> input;
    std::unique_ptr<QAudioOutput> output;
    QIODevice *source = nullptr, *sink = nullptr;
    quint64 bytes = 0;

  public:
    Format microphone() override {
        const auto device = QAudioDeviceInfo::defaultInputDevice();
        auto f = choose(device, 24000);
        input = std::make_unique<QAudioInput>(device, f);
        source = input->start();
        if (!source)
            throw std::runtime_error("Microphone unavailable");
        return format(f);
    }
    QByteArray read() override {
        if (input->state() == QAudio::StoppedState)
            throw std::runtime_error("Microphone stopped");
        return source->readAll();
    }
    void stopInput() override {
        input.reset();
        source = nullptr;
    }
    Format speaker() override {
        const auto device = QAudioDeviceInfo::defaultOutputDevice();
        auto f = choose(device, 24000);
        output = std::make_unique<QAudioOutput>(device, f);
        output->setBufferSize(f.bytesForDuration(80000));
        sink = output->start();
        bytes = 0;
        if (!sink)
            throw std::runtime_error("Speaker unavailable");
        return format(f);
    }
    size_t write(std::string_view data) override {
        if (output->state() == QAudio::StoppedState)
            throw std::runtime_error("Speaker stopped");
        auto count = std::min<qint64>(data.size(), output->bytesFree());
        if (count <= 0)
            return 0;
        auto written = sink->write(data.data(), count);
        if (written < 0)
            throw std::runtime_error("Speaker write failed");
        bytes += written;
        return written;
    }
    quint64 position() override {
        auto buffered = std::max(0, output->bufferSize() - output->bytesFree());
        return (bytes - std::min<quint64>(bytes, buffered)) / output->format().bytesPerFrame();
    }
    bool idle() override { return output->state() == QAudio::IdleState; }
    void stopOutput() override {
        if (output)
            output->reset();
        output.reset();
        sink = nullptr;
    }
};
} // namespace
std::unique_ptr<AudioDevices> systemAudio() { return std::make_unique<Devices>(); }

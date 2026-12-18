#include "modules/tts/client.h"
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <utility>

namespace TTS {
void Client::generateSpeech(quint64 id, const tts_params_t& params, const QString& input,
                            const QString& path) {
    cancel();
    QNetworkRequest request(QUrl(QString::fromStdString(params.server_url)));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(120000);
    if (!params.api_key.empty())
        request.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(params.api_key));
    QJsonObject body{{"model", QString::fromStdString(params.model)},
                     {"voice", QString::fromStdString(params.voice)},
                     {"input", input},
                     {"response_format", MODEL_CAP_CONTAINER_FORMAT}};
    pending = manager.post(request, QJsonDocument(body).toJson());
    connect(pending, &QNetworkReply::finished, this, [this, id, path] {
        auto* reply = std::exchange(pending, nullptr);
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit finished(id, false, reply->errorString());
            return;
        }
        conversion = new QProcess(this);
        auto complete = [this, id, path](bool success) {
            auto* process = std::exchange(conversion, nullptr);
            process->disconnect(this);
            process->deleteLater();
            if (!success) QFile::remove(path);
            emit finished(id, success, success ? path : tr("Speech conversion failed"));
        };
        connect(conversion, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) complete(false);
        });
        connect(conversion, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [complete](int code, QProcess::ExitStatus status) {
                    complete(!code && status == QProcess::NormalExit);
                });
        conversion->start("ffmpeg", {"-loglevel", "error", "-y", "-i", "pipe:0", "-ar",
                                     QString::number(MODEL_CAP_SAMPLE_RATE), "-ac", "1", "-c:a",
                                     MODEL_CAP_CODEC, path});
        conversion->write(reply->readAll());
        conversion->closeWriteChannel();
    });
}

void Client::cancel() {
    if (auto* reply = std::exchange(pending, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (auto* process = std::exchange(conversion, nullptr)) {
        process->disconnect(this);
        process->kill();
        process->waitForFinished();
        QFile::remove(process->arguments().last());
        process->deleteLater();
    }
}
} // namespace TTS

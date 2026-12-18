#include "modules/stt/client.h"
#include <utility>

namespace STT {
Client::Client(QObject* parent) : QObject(parent), server(new ASRServer) {
    server->moveToThread(&worker);
    connect(&worker, &QThread::finished, server, &QObject::deleteLater);
    worker.start();
}

Client::~Client() {
    worker.quit();
    worker.wait();
}

void Client::sendWav(quint64 id, ASRHandler::asr_params params) {
    QMetaObject::invokeMethod(
        server,
        [this, id, params = std::move(params)]() mutable {
            const auto result = server->handle(id, params);
            const bool valid =
                result.request_id == static_cast<ASRHandler::task_id_t>(id) && !result.text.empty();
            QMetaObject::invokeMethod(
                this,
                [this, id, valid, text = QString::fromStdString(result.text)] {
                    emit replyArrived(id, valid, valid ? text : QString());
                },
                Qt::QueuedConnection);
        },
        Qt::QueuedConnection);
}
} // namespace STT

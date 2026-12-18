#include "utils/platformWindowManager.h"
#include "utils/consts.h"
#include <QApplication>
#include <QEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <utility>
#include <QWidget>
namespace {
constexpr auto role = "Live2Desktop Avatar";
constexpr auto org = "SSRVodka Inc.";
Qt::WindowFlags normal(bool hypr) {
    Qt::WindowFlags flags = Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool;
    if (!hypr)
        flags |= Qt::X11BypassWindowManagerHint;
    return flags;
}
QRect workArea(const QJsonObject& o) {
    double scale = o["scale"].toDouble();
    if (scale <= 0)
        return {};
    QSize size(o["width"].toInt(), o["height"].toInt());
    if (o["transform"].toInt() % 2)
        size.transpose();
    auto margins = o["reserved"].toArray();
    if (margins.size() != 4)
        return {};
    return QRect(QPoint(o["x"].toInt(), o["y"].toInt()), size / scale)
        .adjusted(margins[0].toInt(), margins[1].toInt(), -margins[2].toInt(), -margins[3].toInt());
}
} // namespace
QRect PlatformWindowManager::visible(QRect r, const QRect& work) {
    r.setSize(r.size().boundedTo(work.size()));
    r.moveLeft(qBound(work.x(), r.x(), work.right() - r.width() + 1));
    r.moveTop(qBound(work.y(), r.y(), work.bottom() - r.height() + 1));
    return r;
}
void PlatformWindowManager::attach(QWidget* window) {
    widget = window;
    const auto signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    if (!signature.isEmpty() && !qEnvironmentVariableIsEmpty("XDG_RUNTIME_DIR"))
        directory = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + signature + "/";
    widget->setWindowTitle(role);
    widget->setWindowFlags(normal(isHyprland()));
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, org, appName);
    if (!isHyprland()) {
        auto bytes = settings.value("avatar/geometry").toByteArray();
        if (!bytes.isEmpty()) {
            const bool restored = widget->restoreGeometry(bytes);
            auto* screen = restored ? QGuiApplication::screenAt(widget->geometry().center()) : nullptr;
            if (!screen)
                screen = QGuiApplication::primaryScreen();
            widget->setGeometry(visible(widget->geometry(), screen->availableGeometry()));
        }
        return;
    }
    delay.setSingleShot(true);
    connect(&delay, &QTimer::timeout, this, &PlatformWindowManager::query);
    connect(&sampling, &QTimer::timeout, this, [this] {
        if (!busy && !delay.isActive())
            query();
    });
    widget->installEventFilter(this);
    subscribe();
}
void PlatformWindowManager::edit(bool active) {
    editing = active;
    if (isHyprland()) {
        if (active) {
            sampling.start(400);
            schedule(0);
        } else {
            sampling.stop();
            save();
        }
    } else {
        widget->setWindowFlags(active ? Qt::WindowFlags(Qt::WindowStaysOnTopHint) : normal(false));
        widget->show();
        if (!active)
            save();
    }
}
void PlatformWindowManager::beforeClose(std::function<void()> callback) {
    if (closing)
        return;
    if (!isHyprland() || restoring || !widget->isVisible()) {
        if (!isHyprland())
            save();
        callback();
        return;
    }
    closing = std::move(callback);
    QTimer::singleShot(400, this, [this] {
        if (closing)
            std::exchange(closing, {})();
    });
    save();
}
void PlatformWindowManager::save() {
    if (!isHyprland()) {
        if (!editing)
            QSettings(QSettings::defaultFormat(), QSettings::UserScope, org, appName)
                .setValue("avatar/geometry", widget->saveGeometry());
    } else if (!restoring) {
        dirty = true;
        schedule(0);
    }
}
bool PlatformWindowManager::eventFilter(QObject* object, QEvent* event) {
    if (object == widget) {
        if (event->type() == QEvent::Show)
            schedule(80);
        if (!restoring && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
            dirty = true;
            schedule(250);
        }
    }
    return false;
}
void PlatformWindowManager::subscribe() {
    events = new QLocalSocket(this);
    connect(events, &QLocalSocket::readyRead, this, [this] {
        while (events->canReadLine()) {
            auto line = events->readLine();
            if (line.startsWith("openwindow>>") || line.startsWith("movewindow>>") ||
                line.startsWith("monitoradded") || line.startsWith("monitorremoved"))
                schedule(100);
        }
    });
    connect(events, &QLocalSocket::connected, this, [this] { schedule(80); });
    connect(events, &QLocalSocket::disconnected, this, [this] {
        QTimer::singleShot(500, this, [this] { events->connectToServer(directory + ".socket2.sock"); });
    });
    events->connectToServer(directory + ".socket2.sock");
}
void PlatformWindowManager::schedule(int ms) { delay.start(ms); }
void PlatformWindowManager::request(const QByteArray& bytes, std::function<void(QByteArray)> callback) {
    auto* socket = new QLocalSocket(this);
    auto end = [socket, callback = std::move(callback)](bool ok) {
        socket->disconnect();
        auto response = ok ? socket->readAll() : QByteArray{};
        socket->deleteLater();
        callback(response.trimmed());
    };
    connect(socket, &QLocalSocket::connected, this, [socket, bytes] { socket->write(bytes); });
    connect(socket, &QLocalSocket::disconnected, this, [end] { end(true); });
    connect(socket, &QLocalSocket::errorOccurred, this, [end](QLocalSocket::LocalSocketError code) {
        if (code != QLocalSocket::PeerClosedError)
            end(false);
    });
    QTimer::singleShot(700, socket, [end] { end(false); });
    socket->connectToServer(directory + ".socket.sock");
}
void PlatformWindowManager::finish(bool retry) {
    busy = false;
    if (closing) {
        std::exchange(closing, {})();
        return;
    }
    if (retry && ++attempts <= 8) {
        schedule(120);
        return;
    }
    restoring = false;
    attempts = 0;
    target = {};
    targetAddress.clear();
    dirty = false;
}
void PlatformWindowManager::query() {
    if (!widget->isVisible())
        return;
    if (busy) {
        schedule(100);
        return;
    }
    busy = true;
    request("j/clients", [this](QByteArray bytes) {
        QJsonObject match;
        for (auto item : QJsonDocument::fromJson(bytes).array()) {
            auto obj = item.toObject();
            if (obj["pid"].toInt() != QCoreApplication::applicationPid() || !obj["mapped"].toBool() ||
                obj["class"].toString() != appName || obj["initialTitle"].toString() != role)
                continue;
            if (!match.isEmpty()) {
                finish(true);
                return;
            }
            match = obj;
        }
        if (match.isEmpty()) {
            finish(true);
            return;
        }
        request("j/monitors", [this, match](QByteArray monitors) { reconcile(match, monitors); });
    });
}
void PlatformWindowManager::reconcile(QJsonObject window, QByteArray monitors) {
    auto address = window["address"].toString();
    static const QRegularExpression id("^0x[0-9a-fA-F]+$");
    auto at = window["at"].toArray(), size = window["size"].toArray();
    if (!id.match(address).hasMatch() || at.size() != 2 || size.size() != 2 || !widget->isVisible()) {
        finish(true);
        return;
    }
    QRect actual(at[0].toInt(), at[1].toInt(), size[0].toInt(), size[1].toInt());
    QSettings settings(QSettings::defaultFormat(), QSettings::UserScope, org, appName);
    settings.beginGroup("avatar/hyprland");
    const auto output = settings.value("output").toString();
    auto saved = settings.value("rect").toRect();
    QJsonObject current, wanted;
    for (auto item : QJsonDocument::fromJson(monitors).array()) {
        auto m = item.toObject();
        // A dispatcher move can cross an output before the workspace monitor ID changes.
        if (workArea(m).contains(actual.center()) ||
            (current.isEmpty() && m["id"].toInt() == window["monitor"].toInt()))
            current = m;
        if (m["name"].toString() == output)
            wanted = m;
    }
    auto area = workArea(current);
    if (!area.isValid() || !actual.isValid()) {
        finish(true);
        return;
    }
    auto dispatch = [address](QString action, QString args) {
        return QString("/dispatch hl.dsp.window.%1({window=\"address:%2\",%3})")
            .arg(action, address, args)
            .toUtf8();
    };
    if (!window["floating"].toBool()) {
        request(dispatch("float", "action=\"toggle\""),
                [this](QByteArray response) { finish(response == "ok"); });
        return;
    }
    if (!restoring) {
        if ((editing || dirty) && (!wanted.isEmpty() || !saved.isValid() || editing)) {
            settings.setValue("output", current["name"].toString());
            settings.setValue("rect", actual.translated(-area.topLeft()));
        }
        finish();
        return;
    }
    if (!saved.isValid()) {
        finish();
        return;
    }
    if (!wanted.isEmpty())
        area = workArea(wanted);
    if (!area.isValid()) {
        finish(true);
        return;
    }
    if (targetAddress != address) {
        targetAddress = address;
        target = visible(saved.translated(area.topLeft()), area);
    }
    if (actual == target) {
        finish();
        return;
    }
    auto coords = [](int x, int y) { return QString("x=%1,y=%2,relative=false").arg(x).arg(y); };
    request(dispatch("resize", coords(target.width(), target.height())),
            [this, dispatch, coords](QByteArray reply) {
                if (reply != "ok") {
                    finish();
                    return;
                }
                request(dispatch("move", coords(target.x(), target.y())),
                        [this](QByteArray moved) { finish(moved == "ok"); });
            });
}

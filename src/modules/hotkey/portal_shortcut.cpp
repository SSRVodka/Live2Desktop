#include "portal_shortcut.h"
#include <QCoreApplication>
#include <QDBusMetaType>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUuid>

namespace {
constexpr auto service = "org.freedesktop.portal.Desktop";
constexpr auto root = "/org/freedesktop/portal/desktop";
constexpr auto shortcuts = "org.freedesktop.portal.GlobalShortcuts";
constexpr auto requestInterface = "org.freedesktop.portal.Request";
constexpr auto sessionInterface = "org.freedesktop.portal.Session";
constexpr auto action = "toggle-recording";
using ShortcutList = QList<QPair<QString, QVariantMap>>;

// The portal checks the desktop ID even when running directly from a build tree.
QByteArray desktopEntry() {
    auto path = QCoreApplication::applicationFilePath().toUtf8();
    path.replace("\\", "\\\\").replace("\"", "\\\"").replace("$", "\\$").replace("`", "\\`");
    path.replace("\\", "\\\\").replace("%", "%%").replace("\n", "\\n").replace("\r", "\\r");
    return "[Desktop Entry]\nType=Application\nName=Live2Desktop\nNoDisplay=true\nExec=\"" + path + "\"\n";
}

QString temporaryDesktopEntry() {
    const auto location = QStandardPaths::GenericDataLocation;
    const QString name = "applications/Live2Desktop.desktop";
    if (!QStandardPaths::locate(location, name).isEmpty())
        return {};
    QDir data(QStandardPaths::writableLocation(location));
    QFile file(data.filePath(name));
    if (!data.mkpath("applications") || !file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return {};
    const auto entry = desktopEntry();
    if (file.write(entry) != entry.size() || !file.flush()) {
        file.remove();
        return {};
    }
    return file.fileName();
}

QString token() { return "l2d" + QUuid::createUuid().toString(QUuid::Id128); }

QString trigger(int chord) {
    QStringList parts;
    if (chord & Qt::CTRL) parts << "CTRL";
    if (chord & Qt::ALT) parts << "ALT";
    if (chord & Qt::SHIFT) parts << "SHIFT";
    if (chord & Qt::META) parts << "LOGO";
    const int key = chord & ~Qt::KeyboardModifierMask;
    parts << (key >= Qt::Key_F1 ? QString("F%1").arg(key - Qt::Key_F1 + 1) : QString(QChar(key).toLower()));
    return parts.join('+');
}
} // namespace

PortalShortcut::PortalShortcut(const QKeySequence& key)
    : bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus, token())), preferred(trigger(key[0])) {
    qDBusRegisterMetaType<ShortcutList::value_type>();
    qDBusRegisterMetaType<ShortcutList>();
    auto* watcher = new QDBusServiceWatcher(service, bus, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, &PortalShortcut::fail);
    temporaryEntry = temporaryDesktopEntry();
    auto app = QDBusMessage::createMethodCall(service, root, "org.freedesktop.host.portal.Registry", "Register");
    auto* registration = new QDBusPendingCallWatcher(bus.asyncCall(app << QString("Live2Desktop") << QVariantMap{}), this);
    connect(registration, &QDBusPendingCallWatcher::finished, this, [this, registration] {
        registration->deleteLater();
        if (!stopped)
            request("CreateSession", {}, {{"session_handle_token", token()}});
    });
}

PortalShortcut::~PortalShortcut() {
    close();
    QDBusConnection::disconnectFromBus(bus.name());
}

void PortalShortcut::request(const QString& method, QVariantList args, QVariantMap options) {
    // Subscribe before the call so even an immediate portal response is delivered.
    const auto handle = token();
    options.insert("handle_token", handle);
    pending = QString("%1/request/%2/%3").arg(root, bus.baseService().mid(1).replace('.', '_'), handle);
    if (!bus.connect(service, pending, requestInterface, "Response", this,
                     SLOT(response(uint,QVariantMap,QDBusMessage)))) {
        fail();
        return;
    }
    auto message = QDBusMessage::createMethodCall(service, root, shortcuts, method);
    args.append(options);
    message.setArguments(args);
    auto* call = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call, path = pending] {
        QDBusPendingReply<QDBusObjectPath> reply = *call;
        call->deleteLater();
        if (pending == path && (reply.isError() || reply.value().path() != path)) {
            qWarning() << "Global shortcut request failed" << reply.error();
            fail();
        }
    });
}

void PortalShortcut::response(uint code, const QVariantMap& result, const QDBusMessage& message) {
    if (message.path() != pending)
        return;
    pending.clear();
    if (code != 0)
        return fail();
    if (session.isEmpty()) {
        session = result.value("session_handle").toString();
        if (session.isEmpty() ||
            !bus.connect(service, session, sessionInterface, "Closed", this, SLOT(closed(QVariantMap))) ||
            !bus.connect(service, root, shortcuts, "Activated", this,
                         SLOT(activation(QDBusObjectPath,QString,qulonglong,QVariantMap))))
            return fail();
        const ShortcutList keys{{action, {{"description", tr("Toggle Live2Desktop recording")},
                                          {"preferred_trigger", preferred}}}};
        request("BindShortcuts", {QVariant::fromValue(QDBusObjectPath(session)), QVariant::fromValue(keys),
                                  QString()}, {});
        return;
    }
    const auto keys = qdbus_cast<ShortcutList>(result.value("shortcuts"));
    for (const auto& key : keys) {
        if (key.first == action) {
            registered = true;
            return;
        }
    }
    fail();
}

void PortalShortcut::activation(const QDBusObjectPath& handle, const QString& id, qulonglong, const QVariantMap&) {
    if (registered && handle.path() == session && id == action)
        emit activated();
}

void PortalShortcut::closed(const QVariantMap&) {
    session.clear();
    fail();
}

void PortalShortcut::close() {
    stopped = true;
    registered = false;
    if (!pending.isEmpty())
        bus.send(QDBusMessage::createMethodCall(service, pending, requestInterface, "Close"));
    if (!session.isEmpty())
        bus.send(QDBusMessage::createMethodCall(service, session, sessionInterface, "Close"));
    pending.clear();
    session.clear();
    if (!temporaryEntry.isEmpty()) {
        QFile file(temporaryEntry);
        if (file.open(QIODevice::ReadOnly) && file.readAll() == desktopEntry())
            file.remove();
        temporaryEntry.clear();
    }
}

void PortalShortcut::fail() {
    if (stopped)
        return;
    close();
    emit failed();
}

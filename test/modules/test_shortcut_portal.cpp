#include "../profile.h"
#include "modules/hotkey/portal_shortcut.h"
#include <QDBusMetaType>
#include <QDBusVirtualObject>
#include <QSignalSpy>
#include <QTest>

#define CHECK(x) do { if (!(x)) { qCritical("%s failed at %d", #x, __LINE__); return 1; } } while (false)

namespace {
constexpr auto root = "/org/freedesktop/portal/desktop";
constexpr auto interface = "org.freedesktop.portal.GlobalShortcuts";
using Keys = QList<QPair<QString, QVariantMap>>;

struct Portal : QDBusVirtualObject {
    QString session, appId, trigger;
    int closed = 0;
    bool deny = false;
    QString introspect(const QString&) const override { return {}; }
    bool handleMessage(const QDBusMessage& call, const QDBusConnection& bus) override {
        const auto args = call.arguments();
        if (call.member() == "Register") {
            appId = args.first().toString();
            return bus.send(call.createReply());
        }
        if (call.member() == "Close") {
            if (call.path() == session)
                ++closed;
            return true;
        }
        const auto options = qdbus_cast<QVariantMap>(args.last());
        const auto sender = call.service().mid(1).replace('.', '_');
        const auto path = QString("%1/request/%2/%3").arg(root, sender, options["handle_token"].toString());
        QVariantMap result;
        uint status = 0;
        if (call.member() == "CreateSession") {
            session = QString("%1/session/%2/%3").arg(root, sender, options["session_handle_token"].toString());
            result["session_handle"] = session;
        } else if (call.member() == "BindShortcuts" && call.signature() == "oa(sa{sv})sa{sv}") {
            auto keys = qdbus_cast<Keys>(args[1]);
            if (keys.size() != 1 || keys.first().first != "toggle-recording" ||
                args[0].value<QDBusObjectPath>().path() != session)
                return false;
            trigger = keys.first().second["preferred_trigger"].toString();
            result["shortcuts"] = QVariant::fromValue(keys);
            status = deny ? 1 : 0;
        } else {
            return false;
        }
        bus.send(call.createReply(QVariant::fromValue(QDBusObjectPath(path))));
        auto reply = QDBusMessage::createSignal(path, "org.freedesktop.portal.Request", "Response");
        return bus.send(reply << status << result);
    }
};
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    TestProfile profile;
    Portal portal;
    auto bus = QDBusConnection::sessionBus();
    CHECK(profile.isValid() && bus.registerService("org.freedesktop.portal.Desktop"));
    CHECK(bus.registerVirtualObject(root, &portal, QDBusConnection::SubPath));
    const QKeySequence key("Ctrl+Shift+R");
    {
        PortalShortcut binding(key);
        QSignalSpy hits(&binding, &PortalShortcut::activated);
        CHECK(QTest::qWaitFor([&] { return binding.active(); }));
        CHECK(portal.appId == "Live2Desktop" && portal.trigger == "CTRL+SHIFT+r");
        auto send = [&](QString path, QString id) {
            auto signal = QDBusMessage::createSignal(root, interface, "Activated");
            bus.send(signal << QDBusObjectPath(path) << id << qulonglong(1) << QVariantMap{});
        };
        send("/other", "toggle-recording");
        send(portal.session, "other");
        send(portal.session, "toggle-recording");
        CHECK(QTest::qWaitFor([&] { return !hits.empty(); }) && hits.size() == 1);
    }
    CHECK(QTest::qWaitFor([&] { return portal.closed == 1; }));
    portal.deny = true;
    PortalShortcut cancelled(key);
    QSignalSpy failures(&cancelled, &PortalShortcut::failed);
    CHECK(QTest::qWaitFor([&] { return portal.closed == 2; }));
    CHECK(!cancelled.active() && failures.size() == 1);
}

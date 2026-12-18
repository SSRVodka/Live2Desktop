#include "../profile.h"
#include "utils/platformWindowManager.h"
#include <QApplication>
#include <QSettings>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTest>
#include <QWidget>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            qCritical() << __LINE__ << #x;                                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    TestProfile dir;
    CHECK(dir.isValid());
#ifdef Q_OS_WIN
    CHECK(paths::configDir().startsWith(QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA")) + "/"));
    CHECK(paths::dataDir().startsWith(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA")) + "/"));
    CHECK(paths::stateDir() == paths::dataDir() && paths::runtimeDir() == paths::dataDir());
#else
    CHECK(paths::stateDir() == dir.filePath("state/" + app.applicationName()));
    qputenv("XDG_STATE_HOME", "relative");
    CHECK(paths::stateDir() == QDir::homePath() + "/.local/state/" + app.applicationName());
    qputenv("XDG_STATE_HOME", dir.filePath("state").toUtf8());
#endif
    CHECK(PlatformWindowManager::visible({4000, 5, 100, 600}, {10, 30, 500, 400}) ==
          QRect(410, 30, 100, 400));
#ifdef Q_OS_LINUX
    qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
    qputenv("HYPRLAND_INSTANCE_SIGNATURE", "fixture");
    auto path = dir.path() + "/hypr/fixture/";
    QLocalServer server, events;
    CHECK(QDir().mkpath(path) && server.listen(path + ".socket.sock") &&
          events.listen(path + ".socket2.sock"));
    auto config = paths::state();
    config.beginGroup("avatar/hyprland");
    QRect saved(110, 70, 320, 310);
    config.setValue("output", "missing");
    config.setValue("rect", saved);
    bool moved = false, bad = false;
    QObject::connect(&server, &QLocalServer::newConnection, [&] {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::readyRead, socket, [&, socket] {
            auto cmd = socket->readAll();
            if (cmd == "j/clients") {
                auto pid = QByteArray::number(app.applicationPid());
                socket->write(
                    "[{\"mapped\":true,\"pid\":" + pid +
                    R"(,"class":"Live2Desktop","initialTitle":"Chat","address":"0xaaa"},)"
                    "{\"mapped\":true,\"pid\":" +
                    pid +
                    R"(,"class":"Live2Desktop","initialTitle":"Live2Desktop Avatar","address":"0xbbb","floating":true,"monitor":1,"size":[320,310],"at":)" +
                    (moved ? "[110,100]" : "[45,45]") + "}]");
            } else if (cmd == "j/monitors")
                socket->write(
                    R"([{"id":1,"name":"one","width":1800,"height":1200,"scale":1.5,"reserved":[0,30,0,0]}])");
            else {
                bad |= !cmd.contains("address:0xbbb");
                if (cmd.contains("move(")) {
                    bad |= !cmd.contains("x=110,y=100");
                    moved = true;
                }
                socket->write("ok");
            }
            socket->disconnectFromServer();
        });
    });
    QWidget window;
    PlatformWindowManager manager;
    manager.attach(&window);
    window.show();
    CHECK(QTest::qWaitFor([&] { return moved; }, 1500));
    QTest::qWait(250);
    manager.save();
    QTest::qWait(100);
    CHECK(!bad && config.value("rect").toRect() == saved && config.value("output").toString() == "missing");
    server.close();
    bool closed = false;
    manager.beforeClose([&] { closed = true; });
    CHECK(QTest::qWaitFor([&] { return closed; }, 750) && config.value("rect").toRect() == saved);
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
#endif
    QWidget first, second;
    PlatformWindowManager qt, restored;
    qt.attach(&first);
    first.setGeometry(120, 110, 240, 200);
    qt.save();
    restored.attach(&second);
    CHECK(second.geometry() == first.geometry());
}

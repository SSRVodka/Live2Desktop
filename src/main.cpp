#include <QApplication>
#include "config/settings.h"
#include "config/paths.h"
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QTimer>
#include <csignal>
#include <cstdlib>
#include <ctime>

#include "gui/mainWindow.h"
#include "gui/theme.h"
#include "modules/sessionAdapter.h"
#include "drivers/resourceLoader.h"

namespace {
volatile std::sig_atomic_t stopping = 0;
void requestStop(int) {
    stopping = 1;
}
} // namespace

int main(int argc, char** argv) {
    std::srand(std::time(nullptr));
    QApplication app(argc, argv);
    app.setApplicationName(appName);
    ThemeManager::instance();
    const auto assets = QDir(QCoreApplication::applicationDirPath()).filePath(DATA_FROM_BIN);
    if (!QDir::setCurrent(assets)) {
        QMessageBox::critical(nullptr, appName, QObject::tr("Cannot open asset directory %1.").arg(assets));
        return 1;
    }
    const auto runtime = paths::runtimeDir();
    QLockFile lock(runtime + "/app.lock");
    lock.setStaleLockTime(0);
    if (!QDir().mkpath(runtime) || !lock.tryLock()) {
        QMessageBox::critical(nullptr, appName,
                              lock.error() == QLockFile::LockFailedError
                                  ? QObject::tr("Another instance is running.")
                                  : QObject::tr("Cannot create a lock in %1.").arg(runtime));
        return 1;
    }
    ModelCatalog catalog;
    if (!catalog.load()) {
        QMessageBox::critical(nullptr, appName, QObject::tr("Could not read the model catalog."));
        return 1;
    }
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    QString warning;
    const auto options = settings::load(warning);
    if (!warning.isEmpty())
        QMessageBox::warning(nullptr, appName, warning);
    std::unique_ptr<SessionAdapter> adapter;
    try {
        adapter = std::make_unique<SessionAdapter>(options);
    } catch (const std::exception& e) {
        QMessageBox::warning(nullptr, appName,
                             QObject::tr("Could not open agent session. Starting offline.\n") +
                                 QString::fromUtf8(e.what()));
        adapter = std::make_unique<SessionAdapter>(ModuleConfig{});
    }
    mainWindow window(catalog, *adapter);
    QTimer shutdown;
    QObject::connect(&shutdown, &QTimer::timeout, &app, [&] {
        if (stopping)
            window.close();
    });
    shutdown.start(250);
    window.show();
    return app.exec();
}

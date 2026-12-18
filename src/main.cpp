#include <QApplication>
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QTimer>
#include <csignal>
#include <cstdlib>
#include <ctime>

#include "gui/mainWindow.h"
#include "modules/sessionAdapter.h"
#include "drivers/resourceLoader.h"

namespace {
volatile std::sig_atomic_t stopping = 0;
void requestStop(int) { stopping = 1; }
} // namespace

int main(int argc, char** argv) {
    std::srand(std::time(nullptr));
    QApplication app(argc, argv);
    QDir::setCurrent(QCoreApplication::applicationDirPath());
    QLockFile lock("app.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        QMessageBox::critical(
            nullptr, appName,
            QObject::tr("Another instance is running or the application directory is read-only."));
        return 1;
    }
    ModelCatalog catalog;
    if (!catalog.load()) {
        QMessageBox::critical(nullptr, appName, QObject::tr("Could not read the model catalog."));
        return 1;
    }
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    QTimer shutdown;
    QObject::connect(&shutdown, &QTimer::timeout, &app, [&] {
        if (stopping) app.quit();
    });
    shutdown.start(250);
    ModuleConfig settings;
    if (!settings.load(MODULE_CONFIG_FILE_PATH))
        QMessageBox::warning(nullptr, appName,
                             QObject::tr("Cannot load the module settings. Using defaults."));
    SessionAdapter adapter(settings);
    mainWindow window(catalog, adapter);
    window.show();
    return app.exec();
}

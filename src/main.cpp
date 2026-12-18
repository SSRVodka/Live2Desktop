#include <QApplication>
#include "config/settings.h"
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
void requestStop(int) { stopping = 1; }
} // namespace

int main(int argc, char** argv) {
    std::srand(std::time(nullptr));
    QApplication app(argc, argv);
    app.setApplicationName(appName);
    ThemeManager::instance();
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
    QString warning;
    const auto options = settings::load(warning);
    if (!warning.isEmpty())
        QMessageBox::warning(nullptr, appName, warning);
    SessionAdapter adapter(options);
    mainWindow window(catalog, adapter);
    QTimer shutdown;
    QObject::connect(&shutdown, &QTimer::timeout, &app, [&] {
        if (stopping)
            window.close();
    });
    shutdown.start(250);
    window.show();
    return app.exec();
}

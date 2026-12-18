#include <QtCore/QSettings>
#include <QtCore/QPoint>
#include <QtCore/QSize>
#include <QTimer>
#include <QFile>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtGui/QMouseEvent>
#include <QtGui/QWindow>

#include "modules/sessionAdapter.h"
#include "gui/animeWidget.h"
#include "gui/configDialog.h"
#include "gui/mainWindow.h"
#include "config/settings.h"

#include "drivers/resourceLoader.h"

#include "gui/chatBox.h"

#include "utils/logger.h"
#include "utils/platformWindowManager.h"
#include "modules/hotkey/shortcut_handler.h"
using namespace interaction;


#define PREPARE_FOR_POPUP                                                                                    \
    setWindowFlags(windowFlags() & ~Qt::Tool);                                                               \
    show();
#define HIDE_POPUP                                                                                           \
    setWindowFlags(windowFlags() | Qt::Tool);                                                                \
    show();

mainWindow::mainWindow(ModelCatalog& catalog, SessionAdapter& adapter)
    : m_geometryRestored(false), systemTray(new QSystemTrayIcon(this)), app(qApp), catalog(catalog),
      adapter(adapter) {
    setupUi(this);
    setAttribute(Qt::WA_TranslucentBackground);

    // Initialize Hyprland helper and setup platform-specific window flags

    platformHelper.setAppClass(appName);
    setupPlatformWindowFlags();

    animeWidget->initialModel(catalog.current);
    setupTray();

    loadSettings();
    loadStyleSheet();

    if (!adapter.toolsReady())
        systemTray->showMessage(appName, tr("MCP initialization failed"), QSystemTrayIcon::Warning);
    connect(&adapter, &SessionAdapter::playbackAmplitude, animeWidget, &AnimeWidget::setLipSync);
    connect(&adapter, &SessionAdapter::playbackStopped, animeWidget, &AnimeWidget::stopLipSync);
    auto* hotkey = new GlobalHotKeyHandler(this);
    connect(hotkey, &GlobalHotKeyHandler::hotKeyActivate, this, [this] {
        this->adapter.session.toggleRecording(Input::Hotkey);
        const auto& state = this->adapter.session.state();
        if (state.capture == Capture::Recording && state.microphone == Input::Hotkey)
            systemTray->showMessage(appName, tr("Recording started"));
    });
}

mainWindow::~mainWindow() { writeSettings(); }

void mainWindow::loadModels() {
    for (const auto& name : catalog.models) {
        auto* action = new QAction(QString::fromStdString(name), switchActionGroup);
        action->setCheckable(true);
        action->setChecked(name == catalog.current);
        modelList.push_back(action);
    }
}

void mainWindow::setupTray() {
    mainMenu = new QMenu(this);
    switchMenu = new QMenu(this);
    switchMenu->setTitle(tr("Switch"));
    switchActionGroup = new QActionGroup(switchMenu);

    loadModels();

    switchActionGroup->setExclusive(true);
    switchMenu->addActions(modelList);
    connect(switchActionGroup, &QActionGroup::triggered, this, &mainWindow::switchClicked);

    exitAction = new QAction(mainMenu);
    exitAction->setText(tr("Exit"));
    connect(exitAction, &QAction::triggered, this, &mainWindow::exitApp);

    geoEditAction = new QAction(mainMenu);
    geoEditAction->setText(tr("Geometry Edit"));
    geoEditAction->setCheckable(true);
    geoEditAction->setChecked(false);
    connect(geoEditAction, &QAction::toggled, this, &mainWindow::geoEditMode);

    settingsAction = new QAction(mainMenu);
    settingsAction->setText(tr("Settings"));
    connect(settingsAction, &QAction::triggered, this, &mainWindow::config);

    chatAction = new QAction(mainMenu);
    chatAction->setText(tr("Chat"));
    connect(chatAction, &QAction::triggered, this, &mainWindow::chatBegin);

    aboutAction = new QAction(mainMenu);
    aboutAction->setText(tr("About..."));
    connect(aboutAction, &QAction::triggered, this, &mainWindow::aboutAuthor);

    mainMenu->addAction(geoEditAction);
    mainMenu->addAction(settingsAction);
    mainMenu->addAction(tr("Service settings"), this, [this] { settings::edit(this); });
    mainMenu->addAction(chatAction);
    mainMenu->addMenu(switchMenu);
    mainMenu->addSeparator();
    mainMenu->addAction(aboutAction);
    mainMenu->addAction(exitAction);

    systemTray->setIcon(QIcon(QString::fromStdString(catalog.trayIcon)));
    systemTray->setToolTip(appName);
    systemTray->show();
    systemTray->setContextMenu(mainMenu);
}

void mainWindow::exitApp() { app->exit(0); }

void mainWindow::switchClicked(QAction* curAct) {
    const auto name = curAct->text().toStdString();
    if (animeWidget->switchModel(name, [&] { return catalog.select(name); })) return;
    for (auto* action : modelList)
        action->setChecked(action->text().toStdString() == catalog.current);
    QMessageBox::warning(this, appName, tr("Failed to select or save the requested model."));
}

void mainWindow::geoEditMode(bool enter) {
    if (enter) {
        enterGeometryEditMode();
    } else {
        exitGeometryEditMode();
    }
}

void mainWindow::config() {
    PREPARE_FOR_POPUP;
    ConfigDialog dialog(0);
    dialog.setCurrentModel(QString::fromStdString(catalog.current));
    dialog.exec();
    HIDE_POPUP;
}

void mainWindow::chatBegin() {
    PREPARE_FOR_POPUP;
    ChatBox chatBox(adapter, this);
    chatBox.exec();
    HIDE_POPUP;
}

void mainWindow::keyPressEvent(QKeyEvent* event) {
    if (geoEditAction->isChecked()) {
        switch (event->key()) {
        case Qt::Key_Return:
            stdLogger.Debug("Geometry configurations confirmed");
            // FIXME: expedient for Hyprland, get actual position from compositor after resize/move
            if (platformHelper.isHyprland()) {
                QPoint pos;
                QSize size;
                if (platformHelper.saveGeometry(pos, size)) {
                    platformHelper.restoreGeometry(pos, size);
                }
            }
            geoEditAction->setChecked(false);
        }
    }
}

void mainWindow::closeEvent(QCloseEvent* e) {
    stdLogger.Info("App exited normally.");
    this->app->exit(0);
}

void mainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);

    // FIXME: expedient for Hyprland: restore window geometry when window first becomes visible
    // Restore geometry on Hyprland when window first becomes visible
    // Use a delayed call to ensure window is fully mapped by the compositor
    if (platformHelper.isHyprland() && !m_geometryRestored) {
        m_geometryRestored = true;
        // Delay longer to ensure Hyprland has mapped the window
        QTimer::singleShot(1000, this, &mainWindow::restorePlatformGeometry);
    }
}

void mainWindow::writeSettings() {
    if (platformHelper.isHyprland()) {
        stdLogger.Info("Geometry was saved each time the user changes the window geometry on Hyprland");
    } else {
        platformHelper.saveGeometryToSettings("SSRVodka Inc.", appName, "geometry", this);
    }
}

void mainWindow::loadSettings() {
    if (platformHelper.isHyprland()) {
        stdLogger.Info("Restoring geometry from Hyprland later (delayed)");
    } else {
        platformHelper.restoreGeometryFromSettings("SSRVodka Inc.", appName, "geometry", this);
    }
}

void mainWindow::loadStyleSheet() {
    QFile file(":/style.qss");
    if (file.open(QFile::ReadOnly)) {
        QString styleSheet = QLatin1String(file.readAll());
        this->setStyleSheet(styleSheet);
        file.close();
    } else {
        QSystemTrayIcon::MessageIcon msgIcon = QSystemTrayIcon::MessageIcon::Warning;
        this->systemTray->showMessage(appName, tr("Failed to load page style sheet."), msgIcon, 5000);
    }
}

void mainWindow::aboutAuthor() {
    PREPARE_FOR_POPUP;
    QMessageBox::about(0, tr("About me & my program"),
                       QString("<h2>%1</h2>"
                               "<p>Copyright &copy; 2023-2025 SSRVodka Inc. "
                               "%1 is a small application that "
                               "demonstrates numerous Qt classes, "
                               "which is written by C++/Qt.</p>"
                               "If you want to learn more about the application, or report a bug, "
                               "please visit <a href='https://sjtuxhw.top/myBlog/'>my blog</a>"
                               " or visit <a href='https://github.com/SSRVodka'>Github</a> :)")
                           .arg(appName));
    HIDE_POPUP;
}

void mainWindow::setupPlatformWindowFlags() {
    platformHelper.applyWindowFlags(this, platformHelper.getNormalWindowFlags());
}

void mainWindow::restorePlatformGeometry() {
    platformHelper.restoreGeometryFromSettings("SSRVodka Inc.", appName, "geometry", this);
}

void mainWindow::enterGeometryEditMode() {
    if (platformHelper.isHyprland()) {
        // On Hyprland: request resize/move from compositor
        platformHelper.setFloating(true);
        // Use Qt's system resize which works on Wayland via QWindow
        if (QWindow* win = windowHandle()) {
            win->startSystemResize(Qt::TopEdge | Qt::LeftEdge | Qt::RightEdge | Qt::BottomEdge);
        }
    } else {
        // On X11/Windows: Show window frame for manual resize
        platformHelper.applyGeometryEditModeFlags(this);
    }
}

void mainWindow::exitGeometryEditMode() {
    if (platformHelper.isHyprland()) {
        platformHelper.setFloating(true);
    } else {
        platformHelper.restoreNormalModeFlags(this);
    }
}

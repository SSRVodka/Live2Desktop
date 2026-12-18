#include <QtCore/QPoint>
#include <QtCore/QSize>
#include <QInputDialog>
#include "gui/theme.h"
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
#include "gui/shortcuts.h"

#include "utils/logger.h"
#include "utils/platformWindowManager.h"
#include "modules/hotkey/shortcut_handler.h"
using namespace agent;

mainWindow::mainWindow(ModelCatalog& catalog, SessionAdapter& adapter)
    : systemTray(new QSystemTrayIcon(this)), catalog(catalog), adapter(adapter) {
    // The avatar is a tool window. Only explicit shutdown should stop the tray app.
    qApp->setQuitOnLastWindowClosed(false);
    setupUi(this);
    setAttribute(Qt::WA_TranslucentBackground);

    platformHelper.attach(this);

    animeWidget->initialModel(catalog.current);
    setupTray();

    if (!adapter.toolsReady())
        systemTray->showMessage(appName, tr("MCP initialization failed"), QSystemTrayIcon::Warning);
    connect(&adapter, &SessionAdapter::stateChanged, this, [this] {
        switch (this->adapter.session().state().activity()) {
        case Activity::Listening:
            animeWidget->setExpression("listening");
            break;
        case Activity::Thinking:
            animeWidget->setExpression("thinking");
            break;
        case Activity::Speaking:
            animeWidget->setExpression("speaking");
            break;
        case Activity::Idle:
            animeWidget->setExpression("idle");
            break;
        }
    });
    connect(&adapter, &SessionAdapter::playbackAmplitude, animeWidget, &AnimeWidget::setLipSync);
    connect(&adapter, &SessionAdapter::playbackStopped, animeWidget, &AnimeWidget::stopLipSync);
    if (!adapter.captureEnabled())
        return;
    const auto key = Shortcuts::load().record;
    if (GlobalHotKeyHandler::available()) {
        hotkey = new GlobalHotKeyHandler(this);
        connect(hotkey, &GlobalHotKeyHandler::registrationFailed, this, [this] {
            systemTray->showMessage(appName, tr("Recording shortcut unavailable. Use Record in Chat or retry in Keyboard shortcuts."),
                                    QSystemTrayIcon::Warning);
        });
    }
    if (!key.isEmpty() && (!hotkey || !hotkey->bind(key)))
        systemTray->showMessage(appName, tr("Global shortcut %1 unavailable. Use Record in Chat.").arg(key.toString()),
                                QSystemTrayIcon::Warning);
    if (!hotkey)
        return;
    connect(hotkey, &GlobalHotKeyHandler::hotKeyActivate, this, [this] {
        this->adapter.session().toggleRecording(Input::Hotkey);
        const auto& state = this->adapter.session().state();
        if (state.capture == Capture::Recording && state.microphone == Input::Hotkey)
            systemTray->showMessage(appName, tr("Recording started"));
    });
}

mainWindow::~mainWindow() = default;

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
    // A desktop panel can render the exported tray menu with its own scrolling policy.
    if (modelList.size() > 12) {
        switchMenu->addAction(tr("All characters…"), this, &mainWindow::chooseCharacter);
        switchMenu->addSeparator();
    }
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
    mainMenu->addAction(tr("Keyboard shortcuts"), this, [this] {
        if (Shortcuts::edit(this, hotkey) && chat)
            chat->reloadShortcuts();
    });
    ThemeManager::instance().addMenu(mainMenu);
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

void mainWindow::exitApp() {
    platformHelper.beforeClose([] { QCoreApplication::quit(); });
}

void mainWindow::chooseCharacter() {
    QInputDialog picker(this);
    picker.setWindowTitle(tr("Switch character"));
    picker.setLabelText(tr("Character"));
    picker.setOption(QInputDialog::UseListViewForComboBoxItems);
    QStringList names;
    for (auto* action : modelList)
        names.append(action->text());
    picker.setComboBoxItems(names);
    picker.setTextValue(QString::fromStdString(catalog.current));
    picker.resize(360, 440);
    if (picker.exec() == QDialog::Accepted) {
        const int index = names.indexOf(picker.textValue());
        if (index >= 0 && !modelList[index]->isChecked())
            modelList[index]->trigger();
    }
}

void mainWindow::switchClicked(QAction* curAct) {
    const auto name = curAct->text().toStdString();
    if (animeWidget->switchModel(name, [&] { return catalog.select(name); })) {
        if (chat)
            chat->setCharacter(curAct->text());
        return;
    }
    for (auto* action : modelList)
        action->setChecked(action->text().toStdString() == catalog.current);
    QMessageBox::warning(this, appName, tr("Failed to select or save the requested model."));
}

void mainWindow::geoEditMode(bool enter) { platformHelper.edit(enter); }

void mainWindow::config() {
    ConfigDialog dialog(this);
    dialog.setCurrentModel(QString::fromStdString(catalog.current));
    dialog.exec();
}

void mainWindow::chatBegin() {
    if (!chat)
        chat = new ChatBox(adapter, this);
    chat->setCharacter(QString::fromStdString(catalog.current));
    chat->show();
    chat->raise();
    chat->activateWindow();
}

void mainWindow::keyPressEvent(QKeyEvent* event) {
    if (geoEditAction->isChecked() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter))
        geoEditAction->setChecked(false);
    else
        QMainWindow::keyPressEvent(event);
}

void mainWindow::closeEvent(QCloseEvent* e) {
    stdLogger.Info("App exited normally.");
    e->ignore();
    exitApp();
}

void mainWindow::aboutAuthor() {
    QMessageBox::about(this, tr("About me & my program"),
                       QString("<h2>%1</h2>"
                               "<p>Copyright &copy; 2023-2025 SSRVodka Inc. "
                               "%1 is a small application that "
                               "demonstrates numerous Qt classes, "
                               "which is written by C++/Qt.</p>"
                               "If you want to learn more about the application, or report a bug, "
                               "please visit <a href='https://sjtuxhw.top/myBlog/'>my blog</a>"
                               " or visit <a href='https://github.com/SSRVodka'>Github</a> :)")
                           .arg(appName));
}

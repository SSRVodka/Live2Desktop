#include <QtCore/QSettings>
#include <QtCore/QPoint>
#include <QtCore/QSize>
#include <QtCore/QJsonDocument>

#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>

#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtGui/QMouseEvent>
#include <QtGui/QWindow>

#include "modules/chat/mcpRuntime.h"
using nlohmann::json;

#include "config/module_config.h"

#include "gui/animeWidget.h"
#include "gui/configDialog.h"
#include "gui/mainWindow.h"

#include "drivers/resourceLoader.h"

#include "gui/chatBox.h"

#include "modules/audio/audio_recorder.h"
#include "modules/hotkey/shortcut_handler.h"

#include "utils/cleaner.hpp"
#include "utils/logger.h"
#include "utils/platformWindowManager.h"

#define PREPARE_FOR_POPUP setWindowFlags(windowFlags() & ~Qt::Tool); show();
#define HIDE_POPUP setWindowFlags(windowFlags() | Qt::Tool); show();


mainWindow::mainWindow(ModelCatalog& catalog, QApplication* mapp)
    : QMainWindow(nullptr), app(mapp), catalog(catalog),
      systemTray(new QSystemTrayIcon(this)),
      platformHelper(nullptr),
      m_geometryRestored(false) {
    
    setupUi(this);

    if (app == nullptr)
		app = qApp;
    
    setAttribute(Qt::WA_TranslucentBackground);

    // Initialize Hyprland helper and setup platform-specific window flags
    platformHelper = &PlatformWindowManager::instance();
    platformHelper->setAppClass(appName);
    setupPlatformWindowFlags();

    animeWidget->initialModel(catalog.current);
    setupTray();

    loadSettings();
    loadStyleSheet();

    // Geometry will be restored in showEvent when window becomes visible
    // This ensures Hyprland can see the window before attempting to restore

    initMCPServers();
    initClients();
    initGlobalHotKey();
}

mainWindow::~mainWindow() {
    writeSettings();
    stdLogger.Debug("Geometry configurations saved.");

    delete this->chat_client;
    delete this->audio_handler;

    // MCP Client, Servers 等其他资源已经委托全局 Cleaner 回收
}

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
    app->exit(0);
}

void mainWindow::switchClicked(QAction* curAct) {
    const auto name = curAct->text().toStdString();
    if (animeWidget->switchModel(name)) {
        if (catalog.select(name)) return;
        animeWidget->switchModel(catalog.current);
    }
    for (auto* action : modelList)
        action->setChecked(action->text().toStdString() == catalog.current);
    QMessageBox::warning(this, appName, tr("Failed to select or save the requested model."));
}

void mainWindow::geoEditMode(bool enter) {
    if (enter) {
        enterGeometryEditMode();
    }
    else {
        exitGeometryEditMode();
    }
}

void mainWindow::config() {
    PREPARE_FOR_POPUP;
    ConfigDialog dialog(0);
    dialog.setCurrentModel(
        QString::fromStdString(catalog.current)
    );
    int res = dialog.exec();
    HIDE_POPUP;
}

void mainWindow::chatBegin() {
    if (this->is_keyboard_recording) {
        stdLogger.Exception("please stop your keyboard recording first");
        return;
    }

    PREPARE_FOR_POPUP;
    ChatBox chatBox(this);
    int res = chatBox.exec();
    HIDE_POPUP;
}

void mainWindow::keyPressEvent(QKeyEvent *event) {
    if (geoEditAction->isChecked()) {
        switch (event->key()) {
        case Qt::Key_Return:
            stdLogger.Debug("Geometry configurations confirmed");
            // FIXME: expedient for Hyprland, get actual position from compositor after resize/move
            if (platformHelper->isHyprland()) {
                QPoint pos;
                QSize size;
                if (platformHelper->saveGeometry(pos, size)) {
                    platformHelper->restoreGeometry(pos, size);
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

void mainWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);

    // FIXME: expedient for Hyprland: restore window geometry when window first becomes visible
    // Restore geometry on Hyprland when window first becomes visible
    // Use a delayed call to ensure window is fully mapped by the compositor
    if (platformHelper && platformHelper->isHyprland() && !m_geometryRestored) {
        m_geometryRestored = true;
        // Delay longer to ensure Hyprland has mapped the window
        QTimer::singleShot(1000, this, &mainWindow::restorePlatformGeometry);
    }
}

void mainWindow::writeSettings() {
    if (platformHelper->isHyprland()) {
        stdLogger.Info("Geometry was saved each time the user changes the window geometry on Hyprland");
    } else {
        platformHelper->saveGeometryToSettings("SSRVodka Inc.", appName, "geometry", this);
    }

}

void mainWindow::loadSettings() {
    if (platformHelper->isHyprland()) {
        stdLogger.Info("Restoring geometry from Hyprland later (delayed)");
    } else {
        platformHelper->restoreGeometryFromSettings("SSRVodka Inc.", appName, "geometry", this);
    }
    if (!settings.load(MODULE_CONFIG_FILE_PATH))
        systemTray->showMessage(appName, tr("Failed to load module settings"), QSystemTrayIcon::Warning);
    stt_params.model = settings.model;
    stt_params.language = settings.language;
    tts_params = settings.tts;
}

void mainWindow::loadStyleSheet() {
    QFile file(":/style.qss");
	if(file.open(QFile::ReadOnly)){
		QString styleSheet = QLatin1String(file.readAll());
    	this->setStyleSheet(styleSheet);
    	file.close();
	} else {
        QSystemTrayIcon::MessageIcon msgIcon = QSystemTrayIcon::MessageIcon::Warning;
        this->systemTray->showMessage(
            appName,
            tr("Failed to load page style sheet."),
            msgIcon, 5000
        );
    }
}

void mainWindow::initMCPServers() {
    mcp = std::make_unique<McpRuntime>();
    if (!mcp->start(settings))
        systemTray->showMessage(appName, tr("MCP initialization failed"), QSystemTrayIcon::Warning);
}

QJsonArray mainWindow::mcpTools2OAIFormatQJsonArray(std::vector<mcp::tool> vtools) {
    QJsonArray qtools;
    for (const auto &func_tool: vtools) {
        json func_tool_json = func_tool.to_json();
        // use OAI format (inputSchema -> parameters)
        func_tool_json["parameters"] = func_tool_json["inputSchema"];
        func_tool_json.erase("inputSchema");
        json general_tool;
        general_tool["type"] = "function";
        general_tool["function"] = func_tool_json;
        std::string toolStr = general_tool.dump();
        auto toolDoc = QJsonDocument::fromJson(toolStr.data());
        if (toolDoc.isNull()) {
            QString msg = QString::asprintf("failed to parse tool: '%s'. ignored", toolStr.data());
            stdLogger.Exception(msg.toStdString());
            continue;
        }
        qtools.append(toolDoc.object());
    }
    return qtools;
}

void mainWindow::initClients() {
    this->audio_handler = new AudioHandler;
    this->chat_client = new Chat::Client;
    this->is_receiving = false;
    this->is_recording = false;

    // naive implementation: read JSON file directly

    // preparing for client parameters
    this->audio_handler->set_stt_params(this->stt_params);
    this->audio_handler->set_tts_params(this->tts_params);

    stdLogger.Debug("initializing chat client...");
    Chat::Client::chat_params_t cp;
    LLMConfig llm_config = settings.llm;
    std::string chat_url = llm_config.base_url + "/v1/chat/completions";
    cp.server_url = chat_url.data();
    cp.api_key = llm_config.api_key.data();
    cp.model = llm_config.model.data();
    cp.system_prompt = llm_config.system_prompt.data();
    cp.enable_thinking = llm_config.enable_thinking;
    this->chat_client->setChatParams(cp);
    this->chat_client->setTimeout(120000);
    this->chat_client->setUseStream(llm_config.stream);

    chat_client->setTools(mcpTools2OAIFormatQJsonArray(mcp->tools()));

    connect(this->audio_handler, SIGNAL(stt_reply(bool,QString)),
        this, SLOT(recv_stt_reply(bool, QString)));
    connect(this->audio_handler, SIGNAL(tts_reply(bool,QString)),
        this, SLOT(recv_tts_reply(bool, QString)));
    connect(this->chat_client, SIGNAL(asyncResponseReceived(const QString&)),
        this, SLOT(recv_chat_async_reply(QString)));
    connect(this->chat_client, SIGNAL(streamResponseReceived(const QString&)),
        this, SLOT(recv_chat_stream_ready(QString)));
    connect(this->chat_client, SIGNAL(streamFinished()),
        this, SLOT(recv_chat_stream_fin()));
    connect(this->chat_client, SIGNAL(errorOccurred(const QString&)),
        this, SLOT(recv_chat_error(QString)));
    connect(this->chat_client, SIGNAL(toolCallsReceived(const QJsonArray&)),
        this, SLOT(recv_tool_calls(QJsonArray)));
}

void mainWindow::initGlobalHotKey() {
    this->hotkey_handler = new GlobalHotKeyHandler;
    this->is_keyboard_recording = false;

    connect(this->hotkey_handler, SIGNAL(hotKeyActivate()),
        this, SLOT(toggle_keyboard_record()));
}
void mainWindow::toggle_keyboard_record() {
    if (this->is_recording) return; // conflict
    QSystemTrayIcon::MessageIcon msgIcon = QSystemTrayIcon::MessageIcon::Information;

    if (this->is_keyboard_recording) {
        this->is_keyboard_recording = false;
        QString fn = this->audio_handler->get_recorder_unsafe_ptr()->record_stop();
        if (fn.isEmpty()) {
            msgIcon = QSystemTrayIcon::MessageIcon::Warning;
            stdLogger.Exception("failed to record: recorder error");
            this->systemTray->showMessage(
                appName,
                tr("failed to record: recorder error"),
                msgIcon, 5000
            );
            return;
        }
        this->audio_handler->stt_request(fn);
    } else {
        this->is_keyboard_recording = true;
        this->audio_handler->get_recorder_unsafe_ptr()->record();
        this->systemTray->showMessage(
            appName,
            tr("start audio recording"),
            msgIcon, 5000
        );
    }
}
void mainWindow::recv_stt_reply(bool valid, QString transcribed_text) {
    // whatever it comes from (keyboard or chatbox), just send it!
    if ((valid && transcribed_text.isEmpty()) || !valid) {
        stdLogger.Warning("empty speech text from STT client");
        return;
    }
    this->is_receiving = true;
    this->chat_client->sendMessageAsync(transcribed_text);
}
void mainWindow::recv_tts_reply(bool success, QString msg) {
    if (success) {
        // play sound from file
        stdLogger.Info("playing generated audio");
        this->audio_handler->get_recorder_unsafe_ptr()->play(this->last_tts_pending_audio_file);
        // start model lip-sync
        this->animeWidget->startLipSync(this->last_tts_pending_audio_file.toStdString());
    } else {
        stdLogger.Exception("failed to play audio '"
            + this->last_tts_pending_audio_file.toStdString()
            + "' due to: " + msg.toStdString());
    }
}
void mainWindow::recv_chat_async_reply(QString text) {
    this->is_receiving = false;
    // Note: you won't speak out code blocks or your thinkings XP
    text = Chat::Client::removeCodeBlocks(text);
    text = Chat::Client::removeTags("think", text);
    text = Chat::Client::removeBoldAndHashTags(text);
    QString gen_audio_file = this->audio_handler->tts_request(text);
    // we don't care much about exception (only log), because sound is not important :)
    this->last_tts_pending_audio_file = gen_audio_file;
}
void mainWindow::recv_tool_calls(QJsonArray tool_calls) {
    // this->is_receiving = false;
    this->callingTools(tool_calls);
    // this->is_receiving = true;
    // 控制流交给 model
    this->chat_client->continueConversation();
}
void mainWindow::recv_chat_stream_ready(QString chunk) {
    // TODO TTS stream
    this->current_stream_reply_buf += chunk;
}
void mainWindow::recv_chat_stream_fin() {
    // TODO TTS stream
    QString msg = this->current_stream_reply_buf;
    this->current_stream_reply_buf = "";
    this->recv_chat_async_reply(msg);
}
void mainWindow::recv_chat_error(QString msg) {
    this->is_receiving = false;
    stdLogger.Exception("failed to retrieve response message due to client error: "
        + msg.toStdString());
}

void mainWindow::callingTools(const QJsonArray &tool_calls) {

    auto func_args_to_encoded_str = [](const QJsonValue& tool_args)->QString {
        QJsonDocument args_doc;
        if (tool_args.isString()) {
            QString tool_args_intern_str = tool_args.toString();
            args_doc = QJsonDocument::fromJson(tool_args_intern_str.toLocal8Bit().data());
        } else if (tool_args.isObject()) {
            args_doc = QJsonDocument(tool_args.toObject());
        } else if (tool_args.isArray()) {
            args_doc = QJsonDocument(tool_args.toArray());
        } else {
            // unsupported
            return "";
        }
        return args_doc.toJson(QJsonDocument::Compact);
    };

    for (const auto &tool_call: tool_calls) {
        QString tool_name = "<invalid>";
        try {
            if (!tool_call.toObject().contains("function")) {
                throw std::runtime_error("unsupported tool call other than function");
            }
            QJsonObject func_obj = tool_call.toObject()["function"].toObject();
            tool_name = func_obj["name"].toString();
            QString tool_call_id = tool_call.toObject()["id"].toString();
            QJsonValue tool_args;
            QString args_encoded;
            if (func_obj.contains("args")) {
                tool_args = func_obj["args"];
                args_encoded = func_args_to_encoded_str(tool_args);
            } else if (func_obj.contains("arguments")) {
                tool_args = func_obj["arguments"];
                args_encoded = func_args_to_encoded_str(tool_args);
            } else {
                // no arguments
                args_encoded = "{}";
            }
            if (args_encoded.isEmpty()) {
                throw std::runtime_error("unsupported tool arguments format");
            }
            auto result = mcp->call(tool_name.toStdString(), args_encoded.toStdString());
            chat_client->addToolMessage(tool_call_id, QString::fromStdString(result));
        } catch (std::exception &ex) {
            QString msg = QString::asprintf("Error when calling tool: '%s'. Reason: '%s'",
                tool_name.toStdString().data(), ex.what());
            stdLogger.Exception(msg.toStdString());
            // write error to history as well
            this->chat_client->addToolMessage("<invalid>", msg);
        }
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
        .arg(appName)
    );
    HIDE_POPUP;
}

void mainWindow::setupPlatformWindowFlags() {
    platformHelper->applyWindowFlags(this, platformHelper->getNormalWindowFlags());
}

void mainWindow::restorePlatformGeometry() {
    platformHelper->restoreGeometryFromSettings("SSRVodka Inc.", appName, "geometry", this);
}

void mainWindow::enterGeometryEditMode() {
    if (platformHelper->isHyprland()) {
        // On Hyprland: request resize/move from compositor
        platformHelper->setFloating(true);
        // Use Qt's system resize which works on Wayland via QWindow
        if (QWindow* win = windowHandle()) {
            win->startSystemResize(Qt::TopEdge | Qt::LeftEdge | Qt::RightEdge | Qt::BottomEdge);
        }
    } else {
        // On X11/Windows: Show window frame for manual resize
        platformHelper->applyGeometryEditModeFlags(this);
    }
}

void mainWindow::exitGeometryEditMode() {
    if (platformHelper->isHyprland()) {
        platformHelper->setFloating(true);
    } else {
        platformHelper->restoreNormalModeFlags(this);
    }
}

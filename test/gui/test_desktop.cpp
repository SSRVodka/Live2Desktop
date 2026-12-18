#include "../profile.h"
#include "gui/animeWidget.h"
#include "agent/provider.h"
#include "gui/chatBox.h"
#include "gui/theme.h"
#include "gui/configDialog.h"
#include "gui/mainWindow.h"
#include "modules/sessionAdapter.h"
#include "config/jsonFile.h"
#include "config/settings.h"
#include <QApplication>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QTcpServer>
#include <QTcpSocket>
#include <iostream>
#include <QTest>
#include <filesystem>

#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr)) {                                                                                       \
            qCritical() << #expr << "failed at" << __LINE__;                                                 \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

bool rendered(AnimeWidget& widget) {
    const auto frame = widget.grabFramebuffer().convertToFormat(QImage::Format_ARGB32);
    int visible = 0, clear = 0;
    for (int y = 0; y < frame.height(); ++y) {
        for (int x = 0; x < frame.width(); ++x) {
            const int alpha = qAlpha(frame.pixel(x, y));
            visible += alpha > 120;
            clear += alpha == 0;
        }
    }
    return visible > 1000 && clear > 1000;
}

// Advance the device clock explicitly while the renderer changes models.
struct Speaker final : AudioDevices {
    std::atomic<quint64> cursor{0}, frames{0};
    std::atomic<int> starts{0};
    agent::audio::Format speaker() override {
        ++starts;
        return {24000};
    }
    size_t write(std::string_view bytes) override {
        frames += bytes.size() / 2;
        return bytes.size();
    }
    quint64 position() override { return cursor; }
    bool idle() override { return cursor.load() >= frames.load(); }
    void stopOutput() override {}
    agent::audio::Format microphone() override { return {}; }
    QByteArray read() override { return {}; }
    void stopInput() override {}
};

// A real stdio peer keeps discovery and tool execution in the desktop integration test.
int toolServer() {
    using Json = nlohmann::json;
    for (std::string line; std::getline(std::cin, line);) {
        auto request = Json::parse(line);
        if (!request.contains("id"))
            continue;
        Json result = {{"capabilities", Json::object()}};
        if (request["method"] == "tools/list")
            result = Json::parse(
                R"({"tools":[{"name":"draw","description":"draw","inputSchema":{"type":"object","properties":{}}}]})");
        if (request["method"] == "tools/call" && request["params"]["name"] == "draw")
            result = Json::parse(
                R"({"content":[{"type":"text","text":"drawn"},{"type":"image","mimeType":"image/png","data":"iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mNk+A8AAQUBAScY42YAAAAASUVORK5CYII="}]})");
        Json response = {{"jsonrpc", "2.0"}, {"id", request["id"]}, {"result", result}};
        std::cout << response.dump() << std::endl;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--tool")
        return toolServer();
#ifdef Q_OS_LINUX
    if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        return 77;
#endif
    QApplication app(argc, argv);
    namespace fs = std::filesystem;
    const auto original = fs::current_path();
    TestProfile temp;
    CHECK(temp.isValid() && QDir::setCurrent(temp.path()));
#ifdef Q_OS_LINUX
    CHECK(settings::path() == temp.filePath("config/" + app.applicationName() + "/settings.json"));
    CHECK(paths::dataDir() == temp.filePath("data/" + app.applicationName()));
#endif
    QString warning;
    CHECK(!QFile::exists(settings::path()));
    auto initial = settings::load(warning);
    CHECK(!initial.llm && !initial.stt && !initial.tts && !initial.enableMcp && warning.isEmpty());
    CHECK(initial.eventLevel == agent::EventLevel::Info && QFile::exists(settings::path()));
#ifdef Q_OS_UNIX
    CHECK(!(QFile::permissions(settings::path()) & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
    const auto starter = settings::read();
    auto defaults = nlohmann::json::parse(starter.toStdString());
    auto& local = defaults.at("agent");
    CHECK(!initial.dataDirectory.empty() && !local.contains("history") && initial.search);
    auto& speech = local.at("physical");
    CHECK(!local.at("model").at("enabled") && !local.at("mcp").at("enabled"));
    CHECK(!speech.at("hearing").at("enabled") && !speech.at("speech").at("enabled"));
    local["model"]["enabled"] = true;
    auto textOnly = ModuleConfig::parse(defaults.dump());
    CHECK(textOnly.llm && !textOnly.stt && !textOnly.tts && !textOnly.enableMcp);
    local["model"]["enabled"] = false;
    local["model"]["api_key_env"] = "L2D_DISABLED";
    speech["hearing"]["enabled"] = true;
    speech["speech"]["enabled"] = true;
    auto voiceOnly = ModuleConfig::parse(defaults.dump());
    CHECK(!voiceOnly.llm && voiceOnly.stt && voiceOnly.tts && voiceOnly.resolveCredentials().empty());

    const QString minimal = R"({"schema_version":1,"agent":{}})";
    settings::save(minimal);
    bool loaded = false, undone = false;
    QTimer::singleShot(0, [&] {
        auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
        auto* editor = dialog->findChild<QPlainTextEdit*>();
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        for (auto* button : buttons->buttons())
            if (buttons->buttonRole(button) == QDialogButtonBox::ActionRole)
                button->click();
        loaded = editor->toPlainText() == starter && editor->document()->isModified();
        editor->undo();
        undone = editor->toPlainText() == minimal;
        editor->redo();
        dialog->reject();
    });
    settings::edit(nullptr);
    CHECK(loaded && undone && settings::read() == minimal);
    QString voice =
        R"({"agent":{"physical":{"speech":{"enabled":true,"tts":{"endpoint":"http://localhost/speech","model":"voice","voice":"v"}}}}})";
    settings::save(voice);
    CHECK(!initial.tts && settings::load(warning).tts && warning.isEmpty());
    try {
        settings::save(R"({"schema_version":2})");
        CHECK(false);
    } catch (const std::invalid_argument&) {
    }
    CHECK(settings::read() == voice);
#ifdef Q_OS_LINUX
    auto originalFile = settings::path();
    qputenv("XDG_CONFIG_HOME", originalFile.toUtf8());
    auto fallback = settings::load(warning);
    CHECK(!warning.isEmpty() && !fallback.skillRoots.empty() && !fallback.llm);
    try {
        settings::save(R"({"schema_version":1,"agent":{}})");
        CHECK(false);
    } catch (const std::runtime_error&) {
    }
    qputenv("XDG_CONFIG_HOME", temp.filePath("config").toUtf8());
    CHECK(settings::read() == voice);
#endif
    fs::create_directory("Resources");
    for (const auto directory : {"FrameworkShaders", "Resources/Hiyori"})
        fs::copy(original / directory, directory, fs::copy_options::recursive);
    const auto metadata = "Resources/Hiyori/Hiyori.model3.json";
    QFile file(metadata);
    CHECK(file.open(QIODevice::ReadOnly));
    const auto bytes = file.readAll();
    file.close();
    {
        ConfigDialog editor;
        editor.setCurrentModel("Hiyori");
    }
    CHECK(file.open(QIODevice::ReadOnly) && file.readAll() == bytes);
    file.close();

    QTcpServer server;
    CHECK(server.listen(QHostAddress::LocalHost));
    ModuleConfig settings;
    settings.llm.endpoint =
        "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/v1/chat/completions";
    SessionAdapter adapter(settings);
    {
        ChatBox chat(adapter, nullptr);
        chat.inputEdit->setPlainText("hello");
        chat.sendBtn->click();
        CHECK(!chat.inputEdit->isEnabled());
    }
    fs::copy("Resources/Hiyori", "Resources/Second", fs::copy_options::recursive);
    fs::rename("Resources/Second/Hiyori.model3.json", "Resources/Second/Second.model3.json");
    QTcpServer tts;
    CHECK(tts.listen(QHostAddress::LocalHost));
    ModuleConfig talking;
    talking.tts.endpoint = "http://127.0.0.1:" + std::to_string(tts.serverPort()) + "/v1/audio/speech";
    talking.tts.mode = "wav";
    talking.tts.model = "test";
    talking.tts.voice = "demo";
    auto speaker = std::make_unique<Speaker>();
    auto* clock = speaker.get();
    agent::Operation generation = 0;
    agent::CallbackProvider model("default", {}, [&](auto&, auto id, auto&) { generation = id; });
    SessionAdapter voiceSession(talking, &model, std::move(speaker));
    auto& live = voiceSession.session();
    for (int i = 0; i < 2; ++i) {
        AnimeWidget widget;
        widget.initialModel("Hiyori");
        widget.resize(380, 430);
        widget.show();
        QTest::qWait(250);
        CHECK(rendered(widget));
        CHECK(!widget.switchModel("missing"));
        auto invalid = readJson(metadata);
        invalid["FileReferences"]["Textures"] = {"missing.png"};
        CHECK(writeJson(metadata, invalid));
        CHECK(!widget.switchModel("Hiyori"));
        auto valid = nlohmann::json::parse(bytes.toStdString());
        valid["label"] = "猫";
        const auto escaped = valid.dump(-1, ' ', true);
        CHECK(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        CHECK(file.write(escaped.data(), escaped.size()) == qint64(escaped.size()));
        file.close();
        CHECK(!widget.switchModel("Hiyori", [] { return false; }));
        CHECK(rendered(widget));
        QTest::mouseClick(&widget, Qt::LeftButton);
        widget.setExpression("speaking");
        widget.setLipSync(0.3f);
#ifdef Q_OS_LINUX
        ThemeManager::instance().select(i ? "Dark" : "Light");
#endif
        widget.resize(480, 340);
        QTest::qWait(120);
        if (i == 0) {
            float level = 0;
            auto link =
                QObject::connect(&voiceSession, &SessionAdapter::playbackAmplitude, &widget, [&](float rms) {
                    level = rms;
                    widget.setLipSync(rms);
                });
            QObject::connect(&voiceSession, &SessionAdapter::playbackStopped, &widget,
                             &AnimeWidget::stopLipSync);
            CHECK(live.submit("talk"));
            live.chunk(generation, "Speaking now.", true);
            CHECK(QTest::qWaitFor([&] { return tts.hasPendingConnections(); }, 2000));
            auto* peer = tts.nextPendingConnection();
            QByteArray request;
            CHECK(QTest::qWaitFor(
                [&] {
                    request += peer->readAll();
                    return request.endsWith("}");
                },
                2000));
            auto wav = QByteArray::fromStdString(
                agent::audio::wav({24000}, std::string(4096, 'A') + std::string(4096, 0)));
            peer->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(wav.size()) + "\r\n\r\n" +
                        wav);
            peer->disconnectFromHost();
            CHECK(QTest::qWaitFor([&] { return clock->frames == 4096 && level > 0; }, 2000));
            clock->cursor = 1024;
            live.toggleRecording(agent::Input::Hotkey);
            CHECK(live.state().capture == agent::Capture::Idle && live.state().playback == agent::Playback::Playing);
            CHECK(widget.switchModel("Second") && rendered(widget));
            CHECK(live.state().playback == agent::Playback::Playing && clock->starts == 1 &&
                  clock->cursor == 1024);
            CHECK(live.state().history.size() == 1 && live.state().partial == "Speaking now.");
            clock->cursor = 3072;
            CHECK(QTest::qWaitFor([&] { return level == 0; }));
            live.reply(generation, "");
            clock->cursor = 4096;
            CHECK(QTest::qWaitFor([&] { return live.state().playback == agent::Playback::Idle; }));
            CHECK(live.state().history.size() == 2 && clock->starts == 1);
            QObject::disconnect(link);
        } else {
            CHECK(widget.switchModel("Hiyori") && rendered(widget));
            widget.stopLipSync();
        }
    }
    CHECK(server.hasPendingConnections());
    CHECK(adapter.session().state().history.size() == 1);
    ChatBox reopened(adapter, nullptr);
    CHECK(!reopened.inputEdit->isEnabled() && reopened.sendBtn->isEnabled());
    reopened.sendBtn->click();
    CHECK(reopened.inputEdit->isEnabled() && adapter.session().state().history.empty());

    server.nextPendingConnection()->close();
    settings.enableMcp = true;
    settings.servers["fixture"].command = app.applicationFilePath().toStdString();
    settings.servers["fixture"].args = {"--tool"};
    settings.llm.stream = false;
    SessionAdapter tools(settings);
    CHECK(tools.toolsReady() && tools.session().submit("draw"));
    auto respond = [&](QByteArray body) {
        if (!QTest::qWaitFor([&] { return server.hasPendingConnections(); }, 2000))
            return QByteArray{};
        auto* peer = server.nextPendingConnection();
        QByteArray request;
        if (!QTest::qWaitFor(
                [&] {
                    request += peer->readAll();
                    return request.endsWith("}");
                },
                2000))
            return QByteArray{};
        peer->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " +
                    QByteArray::number(body.size()) + "\r\n\r\n" + body);
        peer->disconnectFromHost();
        return request;
    };
    CHECK(
        respond(
            R"({"choices":[{"message":{"tool_calls":[{"id":"a","function":{"name":"draw","arguments":"{}"}}]}}]})")
            .contains("draw"));
    CHECK(respond(R"({"choices":[{"message":{"content":"done"}}]})").contains("drawn"));
    CHECK(QTest::qWaitFor([&] { return tools.session().state().ready(); }, 2000));
    auto& history = tools.session().state().history;
    CHECK(history.size() == 4 && history[2].attachments.size() == 1 && history.back().text == "done");
    ChatBox restored(tools, nullptr);

    ConfigDialog editor;
    editor.setCurrentModel("Hiyori");
    CHECK(editor.motionList->count() > 0);
    editor.motionList->setCurrentRow(0);
    editor.motionRmBtn->click();
    const auto edited = readJson(paths::modelOverride("Hiyori").toStdString());
    CHECK(!readJson(metadata).at("FileReferences").at("Motions").at("Idle").empty());
    CHECK(QFile::remove(metadata));
    ConfigDialog reopenedEditor;
    reopenedEditor.setCurrentModel("Hiyori");
    CHECK(reopenedEditor.motionList->count() == editor.motionList->count());
    qunsetenv("HYPRLAND_INSTANCE_SIGNATURE");
    ModelCatalog catalog{{"Hiyori"}, "Hiyori", ""};
    mainWindow avatar(catalog, adapter);
    avatar.show();
    QTest::qWait(200);
    CHECK(rendered(*avatar.findChild<AnimeWidget*>()));
    CHECK(edited.at("FileReferences").at("Motions").at("Idle").empty());
    CHECK(edited.at("label") == "猫");
    CHECK(edited.at("FileReferences").at("Moc") == "Hiyori.moc3");
    const auto before = settings::read();
    bool survived = false;
    QTimer::singleShot(0, [&] {
        for (int mode = 0; mode < 3; ++mode) {
            auto dismiss = [&] {
                auto* dialog = app.activeModalWidget();
                if (auto* text = dialog->findChild<QPlainTextEdit*>())
                    text->clear();
                if (mode == 1)
                    QTest::keyClick(dialog, Qt::Key_Escape);
                else if (mode == 2)
                    dialog->close();
                else if (auto* model = qobject_cast<ConfigDialog*>(dialog))
                    model->closeBtn->click();
                else
                    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
            };
            QTimer::singleShot(0, dismiss);
            QMetaObject::invokeMethod(&avatar, "config");
            QTimer::singleShot(0, dismiss);
            settings::edit(&avatar);
        }
        QTimer::singleShot(50, [&] {
            survived = avatar.isVisible() && !app.quitOnLastWindowClosed();
            QMetaObject::invokeMethod(&avatar, "exitApp");
        });
    });
    CHECK(app.exec() == 0 && survived && settings::read() == before);
    fs::current_path(original);
}

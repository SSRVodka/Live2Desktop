#include "gui/animeWidget.h"
#include "gui/chatBox.h"
#include "gui/configDialog.h"
#include "modules/sessionAdapter.h"
#include "config/jsonFile.h"
#include <QApplication>
#include <QTcpServer>
#include <QTemporaryDir>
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

int main(int argc, char** argv) {
#ifdef Q_OS_LINUX
    if (qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")) return 77;
#endif
    QApplication app(argc, argv);
    CHECK(argc == 2);
    namespace fs = std::filesystem;
    const auto original = fs::current_path();
    QTemporaryDir temp;
    CHECK(temp.isValid() && QDir::setCurrent(temp.path()));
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
    settings.llm.base_url = "http://127.0.0.1:" + std::to_string(server.serverPort());
    SessionAdapter adapter(settings);
    {
        ChatBox chat(adapter, nullptr);
        chat.inputEdit->setPlainText("hello");
        chat.sendBtn->click();
        CHECK(!chat.inputEdit->isEnabled());
    }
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
        CHECK(widget.startLipSync(argv[1]));
        widget.resize(480, 340);
        QTest::qWait(120);
        CHECK(widget.switchModel("Hiyori"));
        CHECK(rendered(widget));
        widget.stopLipSync();
    }
    CHECK(server.hasPendingConnections());
    CHECK(adapter.session.state().history.size() == 1);
    ChatBox reopened(adapter, nullptr);
    CHECK(!reopened.inputEdit->isEnabled() && reopened.sendBtn->isEnabled());
    reopened.sendBtn->click();
    CHECK(reopened.inputEdit->isEnabled() && adapter.session.state().history.empty());

    ConfigDialog editor;
    editor.setCurrentModel("Hiyori");
    CHECK(editor.motionList->count() > 0);
    editor.motionList->setCurrentRow(0);
    editor.motionRmBtn->click();
    const auto edited = readJson(metadata);
    CHECK(edited.at("FileReferences").at("Motions").at("Idle").empty());
    CHECK(edited.at("label") == "猫");
    CHECK(edited.at("FileReferences").at("Moc") == "Hiyori.moc3");
    fs::current_path(original);
}

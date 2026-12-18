#include "../profile.h"
#include "gui/chatBox.h"
#include "gui/theme.h"
#include "modules/sessionAdapter.h"
#include "agent/provider.h"
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QFileDialog>
#include <QInputMethodEvent>
#include <QListView>
#include <QMenu>
#include <QWheelEvent>
#include <QLineEdit>
#include <QScrollBar>
#include <QScreen>
#include <QTest>
#include <QTimer>
#include <thread>

using namespace agent;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            qCritical() << __LINE__ << #x;                                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    TestProfile dir;
    CHECK(dir.isValid());
    auto& themes = ThemeManager::instance();
    themes.select("Dark");
    auto path = dir.filePath("theme.json");
    CHECK(themes.exportFile(path));
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    auto bytes =
        file.readAll().replace("Dark", "Ocean").replace(themes.current().accent.name().toUtf8(), "#82aaff");
    file.close();
    CHECK(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
    file.close();
    CHECK(themes.importFile(path));
    themes.restore();
    CHECK(themes.current().name == "Ocean" && themes.current().accent.name() == "#82aaff");
    CHECK(file.open(QIODevice::WriteOnly));
    file.write(bytes.replace("#82aaff", "invalid"));
    file.close();
    CHECK(!themes.importFile(path) && themes.current().name == "Ocean");
    QMenu menu;
    for (int i = 0; i < 80; ++i)
        menu.addAction(QString("Character %1").arg(i));
    QTest::qWait(10);
    menu.popup(QPoint(20, 20));
    QTest::qWait(50);
    const auto firstAction = menu.actions().first();
    const auto firstRect = menu.actionGeometry(firstAction);
    CHECK(menu.size() == menu.size().boundedTo(menu.screen()->availableSize()));
    QPoint pos(40, 60);
    QWheelEvent wheel(pos, menu.mapToGlobal(pos), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QApplication::sendEvent(&menu, &wheel);
    CHECK(menu.actionGeometry(firstAction).top() < firstRect.top());
    for (int i = 0; i < 90; ++i)
        QApplication::sendEvent(&menu, &wheel);
    CHECK(menu.rect().contains(menu.actionGeometry(menu.actions().last()).center()));
    menu.hide();

    Operation run = 0;
    CallbackProvider agent("test", {true, true}, [&](const auto&, auto id, const auto&) { run = id; });
    SessionAdapter adapter({}, &agent);
    auto& session = adapter.session();
    ChatBox chat(adapter);
    chat.resize(360, 600);
    chat.show();
    QTest::qWait(80);
    auto* view = chat.findChild<QListView*>("conversation");
    CHECK(view && !chat.isModal() && !chat.recordBtn->isEnabled());
    auto* draft = chat.inputEdit;
    draft->setPlainText("hello");
    QInputMethodEvent composing("ni", {});
    QApplication::sendEvent(draft, &composing);
    QTest::keyClick(draft, Qt::Key_Return);
    CHECK(!run);
    QInputMethodEvent commit;
    commit.setCommitString("你");
    QApplication::sendEvent(draft, &commit);
    QTest::keyClick(draft, Qt::Key_Return, Qt::ShiftModifier);
    CHECK(!run && draft->toPlainText().contains('\n'));
    QSettings shortcuts(paths::configDir() + "/shortcuts.ini", QSettings::IniFormat);
    shortcuts.setValue("ctrlEnter", true);
    shortcuts.setValue("attach", "F6");
    chat.reloadShortcuts();
    CHECK(chat.sendBtn->toolTip().contains("Ctrl+Enter"));
    CHECK(chat.findChild<QToolButton*>("attachImage")->toolTip().contains("F6"));
    QTest::keyClick(draft, Qt::Key_Return);
    CHECK(!run);
    QTest::keyClick(draft, Qt::Key_Return, Qt::ControlModifier);
    CHECK(run && !session.state().ready());
    chat.recordBtn->click();
    session.toggleRecording(Input::Hotkey);
    CHECK(session.state().history.size() == 1 && !session.state().ready());
    auto timestamp = session.state().history.front().timestamp;
    session.toolActivity(run, "draw", true);
    session.chunk(run, "This is **formatted** text.", true);
    QImage image(32, 32, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    CHECK(image.save(&buffer, "PNG"));
    CHECK(session.receive(run, {Modality::Image, png.toStdString()}) == Flow::Accepted);
    CHECK(view->model()->rowCount() == 2 && session.state().images.size() == 1);
    themes.select("Light");
    QTest::qWait(40);
    CHECK(!session.state().ready() && session.state().history.front().timestamp == timestamp);
    session.toolActivity(run, "draw", false);
    session.reply(run, "");
    CHECK(session.state().ready() && session.state().history.back().attachments.size() == 1);
    auto choose = [&](QString name, Qt::GlobalColor color, bool viaKey = false) {
        const auto filePath = dir.filePath(name);
        image.fill(color);
        if (!image.save(filePath))
            return false;
        QTimer::singleShot(20, &chat, [filePath] {
            if (auto* dlg = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                auto* editor = dlg->findChild<QLineEdit*>("fileNameEdit");
                if (editor)
                    editor->setText(filePath);
                static_cast<QDialog*>(dlg)->accept();
                if (dlg->isVisible())
                    dlg->reject();
            }
        });
        if (viaKey)
            QTest::keyClick(draft, Qt::Key_F6);
        else
            chat.findChild<QToolButton*>("attachImage")->click();
        return chat.sendBtn->isEnabled();
    };
    CHECK(choose("first.png", Qt::red, true));
    chat.findChild<QToolButton*>("removeImage")->click();
    CHECK(!chat.sendBtn->isEnabled());
    CHECK(choose("first.png", Qt::red) && choose("replacement.png", Qt::green));
    chat.sendBtn->click();
    auto& frame = session.state().history.back().attachments.at(0);
    CHECK(QImage::fromData(QByteArray::fromStdString(frame.bytes)).pixelColor(0, 0) == Qt::green);
    session.cancel();
    for (int i = 0; i < 55; ++i) {
        CHECK(session.submit("Test message"));
        session.reply(run, "This is a test response.");
    }
    QTest::qWait(100);
    CHECK(view->model()->rowCount() == 112);
    auto* bar = view->verticalScrollBar();
    CHECK(bar->maximum() > 0 && bar->value() == bar->maximum());
    bar->setValue(0);
    auto idx = view->model()->index(0, 0);
    QPersistentModelIndex first(idx);
    auto point = view->visualRect(idx).topRight() + QPoint(-65, 19);
    QTest::mousePress(view->viewport(), Qt::LeftButton, {}, point);
    QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, point + QPoint(42, 0));
    QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
    auto copied = QApplication::clipboard()->text();
    CHECK(!copied.isEmpty());
    CHECK(session.submit("more"));
    session.chunk(run, "more");
    QTest::qWait(80);
    QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
    CHECK(first.isValid() && bar->value() == 0 && copied == QApplication::clipboard()->text());
    chat.hide();
    CHECK(paths::state().contains("chat/geometry"));
    CHECK(!QSettings(paths::configDir() + "/appearance.ini", QSettings::IniFormat).contains("chat/geometry"));
    ChatBox reopened(adapter);
    auto work = chat.screen()->availableGeometry();
    CHECK(reopened.size() == chat.size().boundedTo(work.size()) && !reopened.inputEdit->isEnabled());
    CHECK(work.contains(reopened.geometry()));
    reopened.show();
    auto* paged = reopened.findChild<QListView*>("conversation");
    CHECK(QTest::qWaitFor([&]{return paged->verticalScrollBar()->value()>0;}));
    CHECK(paged->model()->rowCount()==101);
    QPersistentModelIndex live(paged->model()->index(100,0));
    paged->verticalScrollBar()->setValue(0);
    session.chunk(run," text");
    CHECK(paged->model()->rowCount()==114 && live.row()==113 && live.data().toString()=="more text");
    reopened.sendBtn->click();
    CHECK(!live.isValid() && paged->model()->rowCount()==112);
    CHECK(session.state().ready() && view->model()->rowCount() == 112);

    struct Model : ModelProvider {
        Operation current = 0;
        void request(Operation id, const ModelRequest&) override { current = id; }
        void cancelRequest() override {}
    } model;
    std::atomic<bool> release{false};
    SessionAdapter tools({}, &model);
    auto& active = tools.session();
    CHECK(active.addTool({"draw", "Draw an image", "{}", [&](auto&, auto& stop) {
        while (!release && !stop)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return ToolResult{"finished"};
    }}));
    {
        ChatBox initial(tools);
        CHECK(active.submit("draw"));
        active.reply(model.current, "", {{"canvas", "draw", "{}"}});
        CHECK(QTest::qWaitFor([&]{return active.state().history.back().toolStatus == "running";}));
    }
    ChatBox attached(tools);
    auto* rows = attached.findChild<QListView*>("conversation")->model();
    CHECK(rows->rowCount() == 3);
    QPersistentModelIndex call(rows->index(2, 0));
    CHECK(call.data().toString().contains("canvas") && call.data().toString().contains("running"));
    release = true;
    CHECK(QTest::qWaitFor([&]{return !active.usingTools();}));
    CHECK(call.isValid() && call.data().toString().contains("completed"));
    active.reply(model.current, "done");
    CHECK(rows->rowCount() == 4 && active.state().ready());
}

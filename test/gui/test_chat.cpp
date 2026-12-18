#include "gui/chatBox.h"
#include "gui/theme.h"
#include "modules/sessionAdapter.h"
#include "interaction/remote_agent.h"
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
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace interaction;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            qCritical() << __LINE__ << #x;                                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)

int main(int argc, char** argv) {
    QTemporaryDir dir;
    CHECK(dir.isValid());
    qputenv("XDG_CONFIG_HOME", dir.path().toUtf8());
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setApplicationName("Live2DesktopChatTest");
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
    RemoteAgent agent("test", {true, true}, [&](const auto&, auto id, const auto&) { run = id; });
    SessionAdapter adapter({}, &agent);
    auto& session = adapter.session;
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
    QTest::keyClick(draft, Qt::Key_Return);
    CHECK(run && !session.state().ready());
    chat.recordBtn->click();
    session.toggleRecording(Input::Hotkey);
    CHECK(session.state().history.size() == 1 && !session.state().ready());
    auto timestamp = agent.snapshot().front().timestamp;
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
    CHECK(!session.state().ready() && agent.snapshot().front().timestamp == timestamp);
    session.toolActivity(run, "draw", false);
    session.reply(run, "");
    CHECK(session.state().ready() && agent.snapshot().back().attachments.size() == 1);
    auto choose = [&](QString name, Qt::GlobalColor color) {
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
        chat.findChild<QToolButton*>("attachImage")->click();
        return chat.sendBtn->isEnabled();
    };
    CHECK(choose("first.png", Qt::red));
    chat.findChild<QToolButton*>("removeImage")->click();
    CHECK(!chat.sendBtn->isEnabled());
    CHECK(choose("first.png", Qt::red) && choose("replacement.png", Qt::green));
    chat.sendBtn->click();
    auto& frame = agent.snapshot().back().attachments.at(0);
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
    ChatBox reopened(adapter);
    auto work = chat.screen()->availableGeometry();
    CHECK(reopened.size() == chat.size().boundedTo(work.size()) && !reopened.inputEdit->isEnabled());
    CHECK(work.contains(reopened.geometry()));
    reopened.sendBtn->click();
    CHECK(session.state().ready() && view->model()->rowCount() == 112);
}

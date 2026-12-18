#include "../profile.h"
#include "gui/chatBox.h"
#include "modules/sessionAdapter.h"
#include <QApplication>
#include <QInputDialog>
#include <QFileDialog>
#include <QLineEdit>
#include <QLabel>
#include <QTreeWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            qCritical() << __LINE__ << #x;                                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    TestProfile dir;
    QTcpServer server;
    CHECK(dir.isValid() && server.listen(QHostAddress::LocalHost));
    ModuleConfig config;
    config.dataDirectory = std::filesystem::u8path(paths::dataDir().toStdString());
    config.llm.endpoint = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/chat";
    config.llm.model = "test";
    config.llm.system_prompt = "regular-prompt";
    config.llm.images = true;
    std::string second;
    {
        SessionAdapter desktop(config);
        ChatBox chat(desktop);
        chat.show();
        auto* picker = chat.findChild<QToolButton*>("conversations");
        CHECK(picker && picker->isVisible() && desktop.session().id() == "default");
        auto manage = [&](auto action) {
            QTimer::singleShot(0, &chat, [&] {
                auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
                action(dialog, dialog->findChild<QTreeWidget*>());
                dialog->reject();
            });
            picker->click();
        };
        QImage image(10, 10, QImage::Format_RGB32);
        image.fill(Qt::blue);
        auto path = dir.filePath("draft.png");
        CHECK(image.save(path));
        QTimer::singleShot(20, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(app.activeModalWidget());
            dialog->findChild<QLineEdit*>("fileNameEdit")->setText(path);
            static_cast<QDialog*>(dialog)->accept();
        });
        chat.findChild<QToolButton*>("attachImage")->click();
        CHECK(chat.sendBtn->isEnabled());
        chat.inputEdit->setPlainText("first draft");
        manage([](QDialog* dialog, QTreeWidget*) {
            dialog->findChild<QPushButton*>("newConversation")->click();
        });
        second = desktop.session().id();
        CHECK(second != "default" && chat.inputEdit->toPlainText().isEmpty() && !chat.sendBtn->isEnabled());
        manage([](QDialog* dialog, QTreeWidget*) {
            QTimer::singleShot(0, [] {
                auto* edit = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
                edit->setTextValue("Second");
                edit->accept();
            });
            dialog->findChild<QPushButton*>("renameConversation")->click();
        });
        CHECK(chat.findChild<QLabel*>("conversationTitle")->toolTip() == "Second");
        chat.inputEdit->setPlainText("second draft");
        manage([](QDialog* dialog, QTreeWidget* list) {
            list->setCurrentItem(list->topLevelItem(1));
            dialog->findChild<QPushButton*>("openConversation")->click();
        });
        CHECK(chat.inputEdit->toPlainText() == "first draft");
        auto start = [&] {
            chat.sendBtn->click();
            if (!QTest::qWaitFor([&] { return server.hasPendingConnections(); }, 1500))
                return static_cast<QTcpSocket*>(nullptr);
            auto* socket = server.nextPendingConnection();
            QByteArray data;
            return QTest::qWaitFor(
                       [&] {
                           data += socket->readAll();
                           return data.endsWith("}");
                       },
                       1500)
                       ? socket
                       : nullptr;
        };
        auto* first = start();
        CHECK(first && desktop.busy("default"));
        CHECK(desktop.session().state().history.front().attachments.size() == 1);
        desktop.select(second);
        CHECK(chat.inputEdit->toPlainText() == "second draft");
        auto* next = start();
        CHECK(next && desktop.busy(second) && desktop.busy("default"));
        CHECK(desktop.session().state().history.front().attachments.empty());
        bool busy = false;
        manage([&](QDialog* dialog, QTreeWidget* list) {
            busy = list->topLevelItem(1)->text(1) == "Busy" &&
                   !dialog->findChild<QPushButton*>("deleteConversation")->isEnabled();
        });
        CHECK(busy);
        auto stream = [](QTcpSocket* peer, QByteArray text) {
            peer->write("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
                        "data: {\"choices\":[{\"delta\":{\"content\":\"" +
                        text + "\"}}]}\n\n");
        };
        stream(first, "alpha");
        stream(next, "beta");
        CHECK(QTest::qWaitFor([&] { return desktop.session().state().partial == "beta"; }));
        desktop.select("default");
        CHECK(QTest::qWaitFor([&] { return desktop.session().state().partial == "alpha"; }));
        chat.sendBtn->click();
        CHECK(!desktop.busy("default") && desktop.busy(second));
        next->write("data: [DONE]\n\n");
        next->disconnectFromHost();
        CHECK(QTest::qWaitFor([&] { return !desktop.busy(second); }));
        CHECK(desktop.session().state().history.empty());
        desktop.select(second);
        CHECK(desktop.session().state().history.size() == 2 &&
              desktop.session().state().history.back().text == "beta");
        desktop.select("default");
        chat.inputEdit->setPlainText("fail");
        auto* failed = start();
        CHECK(failed);
        desktop.select(second);
        failed->write("HTTP/1.1 500 Error\r\nContent-Length: 0\r\n\r\n");
        failed->disconnectFromHost();
        CHECK(QTest::qWaitFor([&] { return !desktop.busy("default"); }));
        CHECK(desktop.error().isEmpty());
        desktop.select("default");
        CHECK(!desktop.error().isEmpty());
        auto finish = [&](QTcpSocket* peer, const QByteArray& text) {
            stream(peer, text);
            peer->write("data: [DONE]\n\n");
            peer->disconnectFromHost();
        };
        auto triggerTitle = [&]() -> QTcpSocket* {
            chat.inputEdit->setPlainText("Garden question");
            auto* answer = start();
            if (!answer)
                return nullptr;
            finish(answer, "Plant roses");
            if (!QTest::qWaitFor([&] { return server.hasPendingConnections(); }, 1500))
                return nullptr;
            return server.nextPendingConnection();
        };
        auto* title = triggerTitle();
        CHECK(title && !desktop.busy("default"));
        QByteArray request;
        CHECK(QTest::qWaitFor([&] {
            request += title->readAll();
            return request.endsWith("}");
        }));
        CHECK(request.contains("Garden question") && request.contains("Plant roses") &&
              !request.contains("regular-prompt") && !request.contains("\"tools\"") &&
              !request.contains("beta") && !request.contains("image_url"));
        desktop.select(second);
        finish(title, "Rose garden");
        CHECK(QTest::qWaitFor([&] { return desktop.conversations().back().title == "Rose garden"; }));
        CHECK(desktop.title() == "Second");
        desktop.select("default");
        CHECK(desktop.session().state().history.size() == 2 && desktop.title() == "Rose garden");

        desktop.create("New chat");
        auto temporary = desktop.session().id();
        auto* late = triggerTitle();
        CHECK(late);
        desktop.rename(temporary, "My own title");
        finish(late, "Late title");
        QTest::qWait(70);
        CHECK(desktop.title() == "My own title");
        desktop.remove(temporary);
        desktop.create("Untitled");
        temporary = desktop.session().id();
        auto* discarded = triggerTitle();
        CHECK(discarded && desktop.session().submit("/clear"));
        finish(discarded, "Discarded");
        QTest::qWait(70);
        CHECK(desktop.title() == "Untitled" && desktop.session().state().history.empty());
        desktop.remove(temporary);
        desktop.select(second);
    }
    SessionAdapter restored(config);
    CHECK(restored.session().id() == second && restored.title() == "Second");
    CHECK(restored.conversations().back().title == "Rose garden");
    ChatBox chat(restored);
    chat.show();
    auto confirm = [&](QMessageBox::StandardButton choice) {
        QTimer::singleShot(0, &chat, [&] {
            auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
            QTimer::singleShot(
                0, [&] { qobject_cast<QMessageBox*>(app.activeModalWidget())->button(choice)->click(); });
            dialog->findChild<QPushButton*>("deleteConversation")->click();
            dialog->reject();
        });
        chat.findChild<QToolButton*>("conversations")->click();
    };
    confirm(QMessageBox::No);
    CHECK(restored.conversations().size() == 2);
    confirm(QMessageBox::Yes);
    CHECK(restored.conversations().size() == 1 && restored.session().id() == "default");
    confirm(QMessageBox::Yes);
    CHECK(restored.conversations().size() == 1 && restored.session().id() != "default" &&
          restored.session().state().history.empty() && chat.inputEdit->isEnabled());
}

#include "../profile.h"
#include "gui/shortcuts.h"
#include "modules/hotkey/shortcut_handler.h"
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QKeySequenceEdit>
#include <QPushButton>
#include <QTimer>

#define CHECK(x) do { if (!(x)) { qCritical("%s failed at %d", #x, __LINE__); return 1; } } while (false)

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    TestProfile profile;
    CHECK(profile.isValid());
    GlobalHotKeyHandler recorder;
    const QKeySequence chord(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_9);
    CHECK(!recorder.bind(Qt::Key_R));
    if (!GlobalHotKeyHandler::available()) {
        CHECK(!recorder.bind(chord));
    } else if (!GlobalHotKeyHandler::usesPortal()) {
        GlobalHotKeyHandler other;
        CHECK(recorder.bind(chord));
        CHECK(!other.bind(chord));
        CHECK(recorder.bind({}) && other.bind(chord));
    }

    const auto defaults = Shortcuts::load();
    CHECK(defaults.newChat == QKeySequence("Ctrl+N") && defaults.attach == QKeySequence("Ctrl+O"));
    CHECK(!defaults.ctrlEnter && defaults.record == QKeySequence("Ctrl+Shift+R"));
    bool conflict = false;
    QTimer::singleShot(0, [&] {
        auto* dialog = app.activeModalWidget();
        auto keys = dialog->findChildren<QKeySequenceEdit*>();
        auto* save = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save);
        keys[0]->setKeySequence(defaults.attach);
        save->click();
        conflict = dialog->isVisible();
        keys[0]->setKeySequence(chord);
        keys[1]->clear();
        keys[2]->clear();
        dialog->findChild<QComboBox*>()->setCurrentIndex(1);
        save->click();
    });
    CHECK(Shortcuts::edit(nullptr, nullptr) && conflict);
    auto saved = Shortcuts::load();
    CHECK(saved.newChat == chord && saved.attach.isEmpty() && saved.record.isEmpty() && saved.ctrlEnter);
    for (bool accept : {false, true}) {
        QTimer::singleShot(0, [&] {
            auto* buttons = app.activeModalWidget()->findChild<QDialogButtonBox*>();
            buttons->button(QDialogButtonBox::RestoreDefaults)->click();
            buttons->button(accept ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
        });
        CHECK(Shortcuts::edit(nullptr, nullptr) == accept);
        CHECK(Shortcuts::load().newChat == (accept ? defaults.newChat : chord));
    }
    return 0;
}

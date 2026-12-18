#include "shortcuts.h"
#include "config/paths.h"
#include "modules/hotkey/shortcut_handler.h"
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>

namespace {
QString path() { return paths::configDir() + "/shortcuts.ini"; }

QString validationError(const Shortcuts& bindings) {
    QSet<QKeySequence> used;
    for (auto key : {bindings.newChat, bindings.attach, bindings.record}) {
        if (key.isEmpty())
            continue;
        if (!GlobalHotKeyHandler::supported(key))
            return QObject::tr("Use a single shortcut with a letter, digit or function key.");
        if (used.contains(key))
            return QObject::tr("Two actions use %1. Choose a different shortcut.").arg(key.toString());
        for (auto edit : {QKeySequence::Copy, QKeySequence::Cut, QKeySequence::Paste,
                          QKeySequence::Undo, QKeySequence::Redo, QKeySequence::SelectAll})
            if (QKeySequence::keyBindings(edit).contains(key))
                return QObject::tr("%1 is reserved for text editing.").arg(key.toString());
        used.insert(key);
    }
    return {};
}

bool save(const Shortcuts& bindings) {
    QSettings file(path(), QSettings::IniFormat);
    file.setValue("newChat", bindings.newChat.toString());
    file.setValue("attach", bindings.attach.toString());
    file.setValue("record", bindings.record.toString());
    file.setValue("ctrlEnter", bindings.ctrlEnter);
    file.sync();
    return file.status() == QSettings::NoError;
}
} // namespace

Shortcuts Shortcuts::load() {
    QSettings file(path(), QSettings::IniFormat);
    Shortcuts keys;
    const auto read = [&](const char* name, const QKeySequence& fallback) {
        return QKeySequence::fromString(file.value(name, fallback.toString()).toString());
    };
    keys.newChat = read("newChat", keys.newChat);
    keys.attach = read("attach", keys.attach);
    keys.record = read("record", keys.record);
    keys.ctrlEnter = file.value("ctrlEnter", false).toBool();
    return validationError(keys).isEmpty() ? keys : Shortcuts{};
}

bool Shortcuts::edit(QWidget* parent, GlobalHotKeyHandler* recorder) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QObject::tr("Keyboard shortcuts"));
    QFormLayout form(&dialog);
    auto* hint = new QLabel(QObject::tr("Press Ctrl, Alt or Meta with a letter or digit, or use F1 to F12."));
    hint->setWordWrap(true);
    form.addRow(hint);
    auto field = [&](QString label) {
        auto* row = new QHBoxLayout;
        auto* edit = new QKeySequenceEdit;
        auto* clear = new QPushButton(QObject::tr("Clear"));
        clear->setAutoDefault(false);
        QObject::connect(clear, &QPushButton::clicked, edit, &QKeySequenceEdit::clear);
        row->addWidget(edit, 1);
        row->addWidget(clear);
        form.addRow(label, row);
        return edit;
    };
    auto* create = field(QObject::tr("New conversation"));
    auto* image = field(QObject::tr("Attach image"));
    const bool portal = GlobalHotKeyHandler::usesPortal();
    auto* microphone = field(portal ? QObject::tr("Preferred recording shortcut") : QObject::tr("Record globally"));
    auto* send = new QComboBox;
    send->addItems({"Enter", "Ctrl+Enter"});
    form.addRow(QObject::tr("Send message"), send);
    if (portal) {
        auto* info = new QLabel(QObject::tr("Your desktop assigns the final shortcut. On Hyprland, bind "
                                            "Live2Desktop:toggle-recording in your compositor configuration."));
        info->setWordWrap(true);
        form.addRow(info);
    }
    if (!recorder)
        form.addRow(new QLabel(GlobalHotKeyHandler::available()
                                   ? QObject::tr("Enable hearing to use global recording.")
                                   : QObject::tr("Global recording is unavailable in this session.")));
    auto* error = new QLabel;
    error->setWordWrap(true);
    form.addRow(error);
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel |
                             QDialogButtonBox::RestoreDefaults);
    form.addRow(&buttons);
    auto populate = [&](const Shortcuts& keys) {
        create->setKeySequence(keys.newChat);
        image->setKeySequence(keys.attach);
        microphone->setKeySequence(keys.record);
        send->setCurrentIndex(keys.ctrlEnter);
        error->clear();
    };
    const auto initial = load();
    populate(initial);
    if (recorder && !portal)
        recorder->bind({}); // Allow the editor to capture the current global shortcut.
    QObject::connect(buttons.button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked,
                     &dialog, [&] { populate({}); });
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const Shortcuts next{create->keySequence(), image->keySequence(), microphone->keySequence(),
                             send->currentIndex() == 1};
        error->setText(validationError(next));
        if (!error->text().isEmpty())
            return;
        if (recorder && !portal && !recorder->bind(next.record)) {
            error->setText(QObject::tr("Recording shortcut unavailable. Choose another or clear it."));
            return;
        }
        if (!save(next)) {
            if (recorder && !portal)
                recorder->bind({});
            error->setText(QObject::tr("Could not save shortcuts to %1.").arg(path()));
            return;
        }
        if (recorder && portal && (next.record != initial.record || !recorder->portalActive()))
            recorder->bind(next.record);
        dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted)
        return true;
    if (recorder && !portal && !recorder->bind(initial.record))
        QMessageBox::warning(parent, dialog.windowTitle(), QObject::tr("Recording shortcut unavailable."));
    return false;
}

#include "config/settings.h"
#include "config/paths.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QFontDatabase>
#include <QVBoxLayout>
#include <QLabel>
#include <QMessageBox>

static QString starterSettings() {
    static const QString text = [] {
        Q_INIT_RESOURCE(resources);
        QFile file(":/config/settings.json");
        if (!file.open(QIODevice::ReadOnly))
            throw std::runtime_error("Cannot read the settings template");
        return QString::fromUtf8(file.readAll());
    }();
    return text;
}

namespace settings {
QString path() {
    return paths::configDir() + "/settings.json";
}
QString read() {
    QFile f(path());
    if (!f.exists())
        return starterSettings();
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("Cannot read settings.json");
    return QString::fromUtf8(f.readAll());
}
ModuleConfig load(QString& warning) {
    warning.clear();
    ModuleConfig settings;
    try {
        settings = ModuleConfig::parse(read().toStdString(),
                                       std::filesystem::u8path(paths::configDir().toStdString()));
        if (!QFile::exists(path()))
            save(starterSettings());
        for (auto& error : settings.resolveCredentials())
            warning += QString::fromStdString(error) + "\n";
    } catch (const std::exception& e) {
        warning = QString::fromUtf8(e.what());
    }
    settings.dataDirectory = std::filesystem::u8path(paths::dataDir().toStdString());
    return settings;
}
void save(const QString& text) {
    const auto bytes = text.toUtf8();
    ModuleConfig::parse(bytes.toStdString(), std::filesystem::u8path(paths::configDir().toStdString()));
    QSaveFile file(path());
    if (!QDir().mkpath(paths::configDir()) || !file.open(QIODevice::WriteOnly))
        throw std::runtime_error("Cannot open settings.json for writing");
#ifdef Q_OS_UNIX
    if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        throw std::runtime_error("Cannot restrict settings.json permissions");
#endif
    if (file.write(bytes) != bytes.size() || !file.commit())
        throw std::runtime_error("Cannot save settings.json");
}
void edit(QWidget* owner) {
    QDialog dialog(owner);
    dialog.setWindowTitle("Service settings");
    dialog.resize(640, 480);
    QVBoxLayout layout(&dialog);
    auto* help =
        new QLabel("Set enabled to true for model, hearing or speech. Enter each endpoint, model "
                   "and voice. Use api_key_env for an environment variable or api_key for a plaintext key.\n"
                   "Choose off, error, warn, info or debug for event_level. Save and restart to apply.");
    help->setWordWrap(true);
    layout.addWidget(help);
    auto* location = new QLabel(path());
    location->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout.addWidget(location);
    QPlainTextEdit editor;
    editor.setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    QString starter;
    try {
        starter = starterSettings();
        editor.setPlainText(read());
    } catch (const std::exception& e) {
        QMessageBox::warning(owner, "Settings", e.what());
        return;
    }
    layout.addWidget(&editor);
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto* loadTemplate = buttons.addButton("Load template", QDialogButtonBox::ActionRole);
    loadTemplate->setToolTip("Replace the editor contents. Use Undo to restore your edits.");
    QObject::connect(loadTemplate, &QPushButton::clicked, &dialog, [&] {
        editor.selectAll();
        editor.insertPlainText(starter);
        editor.moveCursor(QTextCursor::Start);
    });
    layout.addWidget(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (!editor.document()->isModified()) {
            dialog.accept();
            return;
        }
        try {
            save(editor.toPlainText());
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, "Settings", e.what());
            return;
        }
        dialog.accept();
    });
    dialog.exec();
}
} // namespace settings

#include "config/settings.h"
#include <QStandardPaths>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QPlainTextEdit>
#include <QVBoxLayout>
#include <QLabel>
#include <QMessageBox>
namespace settings {
QString path() {
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/settings.json";
}
QString read() {
    QFile f(path());
    if (!f.exists())
        return "{\"schema_version\": 1}\n";
    if (!f.open(QIODevice::ReadOnly))
        throw std::runtime_error("Cannot read settings.json");
    return QString::fromUtf8(f.readAll());
}
ModuleConfig load(QString& warning) {
    try {
        auto settings = ModuleConfig::parse(read().toStdString());
        for (auto& error : settings.resolveCredentials())
            warning += QString::fromStdString(error) + "\n";
        return settings;
    } catch (const std::exception& e) {
        warning = QString::fromUtf8(e.what());
        return {};
    }
}
void edit(QWidget* owner) {
    QDialog dialog(owner);
    dialog.setWindowTitle("Service settings");
    dialog.resize(640, 480);
    QVBoxLayout layout(&dialog);
    layout.addWidget(new QLabel("Changes apply on restart.\n" + path()));
    QPlainTextEdit editor;
    try {
        editor.setPlainText(read());
    } catch (const std::exception& e) {
        QMessageBox::warning(owner, "Settings", e.what());
        return;
    }
    layout.addWidget(&editor);
    QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    QObject::connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(&buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (!editor.document()->isModified()) {
            dialog.accept();
            return;
        }
        const auto bytes = editor.toPlainText().toUtf8();
        try {
            ModuleConfig::parse(bytes.toStdString());
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, "Settings", e.what());
            return;
        }
        QSaveFile file(path());
        if (!QDir().mkpath(QFileInfo(path()).absolutePath()) || !file.open(QIODevice::WriteOnly) ||
            file.write(bytes) != bytes.size() || !file.commit()) {
            QMessageBox::warning(&dialog, "Settings", "Cannot save settings.json");
            return;
        }
        dialog.accept();
    });
    dialog.exec();
}
} // namespace settings

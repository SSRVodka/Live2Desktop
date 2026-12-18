#include "theme.h"
#include "config/paths.h"
#include <QApplication>
#include <QFileDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QSettings>
#include <optional>

namespace {
QString path() {
    return paths::configDir() + "/appearance.ini";
}
const QMap<QString, QColor Theme::*> colors{{"background", &Theme::background},
                                            {"surface", &Theme::surface},
                                            {"text", &Theme::text},
                                            {"secondaryText", &Theme::secondaryText},
                                            {"accent", &Theme::accent},
                                            {"userBubble", &Theme::userBubble},
                                            {"assistantBubble", &Theme::assistantBubble},
                                            {"border", &Theme::border},
                                            {"error", &Theme::error}};
QByteArray encode(const Theme& theme) {
    QJsonObject values;
    for (auto it = colors.begin(); it != colors.end(); ++it)
        values[it.key()] = (theme.*it.value()).name();
    return QJsonDocument(QJsonObject{{"name", theme.name},
                                     {"colors", values},
                                     {"radius", theme.radius},
                                     {"fontSize", theme.fontSize}})
        .toJson();
}
std::optional<Theme> decode(const QByteArray& bytes) {
    const auto root = QJsonDocument::fromJson(bytes).object();
    Theme theme;
    theme.name = root["name"].toString().trimmed();
    theme.radius = root["radius"].toInt(-1);
    theme.fontSize = root["fontSize"].toInt(-1);
    if (theme.name.isEmpty() || theme.name.size() > 48 || theme.radius < 0 || theme.radius > 24 ||
        theme.fontSize < 12 || theme.fontSize > 22)
        return {};
    auto values = root["colors"].toObject();
    for (auto it = colors.begin(); it != colors.end(); ++it) {
        QString hex = values[it.key()].toString();
        QColor color(hex);
        if (!color.isValid() || color.name().compare(hex, Qt::CaseInsensitive) != 0)
            return {};
        theme.*it.value() = color;
    }
    return theme;
}
} // namespace
QColor Theme::onAccent() const { return qGray(accent.rgb()) > 140 ? QColor("#1b1917") : QColor(Qt::white); }
ThemeManager& ThemeManager::instance() {
    static ThemeManager manager;
    return manager;
}
ThemeManager::ThemeManager() {
    QApplication::setStyle("Fusion");
    restore();
}
void ThemeManager::restore() {
    themes.clear();
    themes.insert("Dark", {"Dark", "#191918", "#252523", "#f2f0eb", "#b0ada5", "#edbd91", "#44372f",
                           "#292927", "#464540", "#ffa39b", 11});
    themes.insert("Light", {"Light", "#f6f4f0", "#ffffff", "#26231f", "#69645f", "#874523", "#f1dfd0",
                            "#ffffff", "#d8d4cc", "#a12b27", 11});
    QSettings settings(path(), QSettings::IniFormat);
    for (const auto& item : settings.value("themes").toList()) {
        auto t = decode(item.toByteArray());
        if (t && !themes.contains(t->name))
            themes.insert(t->name, *t);
    }
    apply(themes.value(settings.value("selected").toString(), themes.value("Dark")));
}
void ThemeManager::select(const QString& name) {
    if (!themes.contains(name))
        return;
    QSettings settings(path(), QSettings::IniFormat);
    settings.setValue("selected", name);
    apply(themes.value(name));
}
bool ThemeManager::importFile(const QString& fileName) {
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536)
        return false;
    auto imported = decode(file.readAll());
    if (!imported || imported->name == "Dark" || imported->name == "Light")
        return false;
    auto updated = themes;
    updated.insert(imported->name, *imported);
    QVariantList saved;
    for (const auto& theme : updated)
        if (theme.name != "Dark" && theme.name != "Light")
            saved.append(encode(theme));
    QSettings settings(path(), QSettings::IniFormat);
    settings.setValue("themes", saved);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return false;
    themes = updated;
    select(imported->name);
    return true;
}
bool ThemeManager::exportFile(const QString& fileName) const {
    QSaveFile file(fileName);
    auto bytes = encode(selected);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
void ThemeManager::addMenu(QMenu* parent) {
    auto* menu = parent->addMenu(tr("Appearance"));
    connect(menu, &QMenu::aboutToShow, menu, [this, menu] {
        menu->clear();
        for (const auto& name : themes.keys()) {
            auto* option =
                menu->addAction(QString(name).replace("&", "&&"), this, [this, name] { select(name); });
            option->setCheckable(true);
            option->setChecked(selected.name == name);
        }
        menu->addSeparator();
        menu->addAction(tr("Import theme…"), this, [this, menu] {
            const auto file =
                QFileDialog::getOpenFileName(menu, tr("Import theme"), {}, tr("JSON theme (*.json)"));
            if (!file.isEmpty() && !importFile(file))
                QMessageBox::warning(menu, tr("Appearance"),
                                     tr("Cannot import this theme. Check its colors, font size, radius and "
                                        "unique name. Light and Dark are reserved."));
        });
        menu->addAction(tr("Export theme…"), this, [this, menu] {
            const auto file = QFileDialog::getSaveFileName(menu, tr("Export theme"), "theme.json",
                                                           tr("JSON theme (*.json)"));
            if (!file.isEmpty() && !exportFile(file))
                QMessageBox::warning(menu, tr("Appearance"), tr("Cannot save this theme."));
        });
    });
}
void ThemeManager::apply(const Theme& theme) {
    selected = theme;
    QPalette p;
    for (auto role : {QPalette::Window, QPalette::AlternateBase})
        p.setColor(role, theme.background);
    for (auto role : {QPalette::Base, QPalette::Button, QPalette::ToolTipBase})
        p.setColor(role, theme.surface);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText}) {
        p.setColor(role, theme.text);
        p.setColor(QPalette::Disabled, role, theme.secondaryText);
    }
    p.setColor(QPalette::PlaceholderText, theme.secondaryText);
    p.setColor(QPalette::Link, theme.accent);
    p.setColor(QPalette::Highlight, theme.accent);
    p.setColor(QPalette::HighlightedText, theme.onAccent());
    qApp->setPalette(p);
    auto font = qApp->font();
    font.setPixelSize(theme.fontSize);
    qApp->setFont(font);
    QString css = R"(
        QDialog, QMenu {background:%1; color:%2;}
        QToolTip {background:%3;color:%2;border:1px solid %4;padding:4px;}
        QPushButton, QPlainTextEdit, QListWidget, QLineEdit {background:%3; color:%2; border:1px solid %4; border-radius:7px; padding:6px;}
        QPushButton:hover, QPushButton:focus, QPlainTextEdit:focus, QListWidget:focus, QLineEdit:focus {border-color:%5;}
        QPushButton:disabled {color:%6; background:%1;}
        QMenu {menu-scrollable: 1; padding:5px; border:1px solid %4;}
        QMenu::item {padding:7px 20px; border-radius:5px;}
        QMenu::item:selected {background:%5; color:%7;}
        QMenu::separator {height:1px;background:%4;margin:4px;}
        QFrame#divider {background:%4;}
        QFrame#composer {background:%3;border:1px solid %4;border-radius:%8px;}
        QTextEdit#draft {background:transparent; color:%2; border:none; padding:0;}
        QTreeWidget#conversationList {background:%1;border:none;outline:none;}
        QTreeWidget#conversationList::item {padding:0 6px;}
        QTreeWidget#conversationList::item:selected {background:%5;color:%7;}
        QListView#conversation {background:%1;border:none;outline:none;}
        QLabel#muted {color:%6;}
        QLabel#notice {color:%9;}
        QToolButton {background:transparent; border:1px solid transparent; border-radius:12px;}
        QToolButton:hover {background:%4;}
        QToolButton:focus {border-color:%5;}
        QToolButton#send:enabled {background:%5; border-radius:17px;}
        QToolButton#send:disabled {background:%4; border-radius:17px;}
        QToolButton::menu-indicator {image:none;}
        QScrollBar:vertical {background:transparent; width:7px;}
        QScrollBar::handle:vertical {background:%4; border-radius:3px; min-height:20px;}
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {height:0;}
        QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical {background:transparent;}
    )";
    qApp->setStyleSheet(css.arg(theme.background.name(), theme.text.name(), theme.surface.name(),
                                theme.border.name(), theme.accent.name(), theme.secondaryText.name(),
                                theme.onAccent().name(), QString::number(theme.radius), theme.error.name()));
    emit changed();
}

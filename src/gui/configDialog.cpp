#include "gui/configDialog.h"
#include "config/jsonFile.h"
#include "config/paths.h"
#include "drivers/resourceLoader.h"
#include "utils/consts.h"
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

using nlohmann::json;

ConfigDialog::ConfigDialog(QWidget* parent) : QDialog(parent) { setupUi(this); }

void ConfigDialog::setCurrentModel(const QString& name) {
    currentModelName->setText(name);
    directory = RESOURCE_ROOT_DIR + name + "/";
    path = paths::modelOverride(name);
    try {
        auto root = readJson(modelMetadata(name.toStdString()));
        auto& refs = root.at("FileReferences");
        for (const auto group : {"Expressions", "Idle", "TapBody"}) {
            auto& entries = std::string(group) == "Expressions" ? refs[group] : refs["Motions"][group];
            if (entries.is_null()) entries = json::array();
            if (!entries.is_array()) throw std::runtime_error("Invalid model metadata");
            for (const auto& entry : entries) {
                entry.at("File").get<std::string>();
                if (entry.contains("Name")) entry.at("Name").get<std::string>();
            }
        }
        document = std::move(root);
        refresh();
    } catch (const std::exception&) {
        setEnabled(false);
        QMessageBox::warning(this, appName, tr("Could not read model metadata."));
    }
}

void ConfigDialog::refresh() {
    expressionList->clear();
    motionList->clear();
    const auto& refs = document.at("FileReferences");
    for (const auto& item : refs.at("Expressions"))
        expressionList->addItem(
            QString::fromStdString(item.value("Name", item.at("File").get<std::string>())));
    for (const auto group : {"Idle", "TapBody"}) {
        for (const auto& item : refs.at("Motions").at(group)) {
            QString text = QString::fromStdString(item.at("File").get<std::string>());
            if (std::string(group) == "Idle") text += IDLE_SUFFIX;
            motionList->addItem(text);
        }
    }
}

void ConfigDialog::save(json next) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !writeJson(path.toStdString(), next)) {
        QMessageBox::warning(this, appName, tr("Could not save model changes."));
        return;
    }
    document = std::move(next);
    refresh();
}

void ConfigDialog::addFiles(bool expressions) {
    const auto paths = QFileDialog::getOpenFileNames(this, appName, directory,
                                                     expressions ? tr("Expression (*.exp3.json)")
                                                                 : tr("Motion (*.motion3.json)"));
    if (paths.isEmpty()) return;
    auto next = document;
    auto& refs = next["FileReferences"];
    for (const auto& file : paths) {
        const auto relative = QDir(directory).relativeFilePath(file).toStdString();
        if (expressions)
            refs["Expressions"].push_back({{"File", relative}, {"Name", relative}});
        else
            refs["Motions"][idleCheckBox->isChecked() ? "Idle" : "TapBody"].push_back(
                {{"File", relative},
                 {"FadeInTime", DEFAULT_FADE_IN_TIME},
                 {"FadeOutTime", DEFAULT_FADE_OUT_TIME}});
    }
    save(std::move(next));
}

void ConfigDialog::removeFiles(bool expressions) {
    auto* list = expressions ? expressionList : motionList;
    if (list->selectedItems().isEmpty()) return;
    auto next = document;
    auto& refs = next["FileReferences"];
    auto& motions = refs["Motions"];
    const int idle = int(motions["Idle"].size());
    for (int row = list->count() - 1; row >= 0; --row) {
        if (!list->item(row)->isSelected()) continue;
        if (expressions)
            refs["Expressions"].erase(row);
        else if (row < idle)
            motions["Idle"].erase(row);
        else
            motions["TapBody"].erase(row - idle);
    }
    save(std::move(next));
}

void ConfigDialog::on_expressionAddBtn_clicked() { addFiles(true); }
void ConfigDialog::on_motionAddBtn_clicked() { addFiles(false); }
void ConfigDialog::on_expressionRmBtn_clicked() { removeFiles(true); }
void ConfigDialog::on_motionRmBtn_clicked() { removeFiles(false); }

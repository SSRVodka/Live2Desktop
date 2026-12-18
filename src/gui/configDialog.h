#include <nlohmann/json.hpp>
/**
 * @file configDialog.h
 * @brief Configurations dialog for the application.
 *
 * @author SSRVodka
 * @date   Feb 12, 2024
 */

#pragma once

#include <QtWidgets/QDialog>

#include "ui_configDialog.h"

class ConfigDialog : public QDialog, public Ui::configDialog {
    Q_OBJECT
  public:
    ConfigDialog(QWidget* parent = nullptr);

  public slots:
    void setCurrentModel(const QString& modelName);

  private slots:
    void on_expressionAddBtn_clicked();
    void on_motionAddBtn_clicked();
    void on_expressionRmBtn_clicked();
    void on_motionRmBtn_clicked();

  private:
    void addFiles(bool expressions);
    void removeFiles(bool expressions);
    void refresh();
    void save(nlohmann::json next);
    QString directory;
    std::string path;
    nlohmann::json document;
};

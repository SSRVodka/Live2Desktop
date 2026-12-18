/**
 * @file mainWindow.h
 * @brief Main window for the application.
 *
 * @author SSRVodka
 * @date   Feb 12, 2024
 */

#pragma once

#include <QApplication>
#include <QActionGroup>
#include <QAction>
#include <QSystemTrayIcon>
#include "ui_mainWindow.h"
#include "drivers/resourceLoader.h"
#include "utils/platformWindowManager.h"
class SessionAdapter;
class ChatBox;
class GlobalHotKeyHandler;

class mainWindow : public QMainWindow, public Ui::mainWindow {
    Q_OBJECT

  public:
    mainWindow(ModelCatalog& catalog, SessionAdapter& adapter);
    ~mainWindow();

  protected:
    void closeEvent(QCloseEvent* e) override;
    void keyPressEvent(QKeyEvent* event) override;

  private slots:
    void exitApp();
    void switchClicked(QAction* curAct);
    void geoEditMode(bool enter);
    void config();
    void chatBegin();

    void aboutAuthor();

  private:
    ChatBox* chat = nullptr;
    GlobalHotKeyHandler* hotkey = nullptr;

    void chooseCharacter();
    void loadModels();
    void setupTray();

    PlatformWindowManager platformHelper;

    QSystemTrayIcon* systemTray;
    QMenu* mainMenu;

    QMenu* switchMenu;
    QList<QAction*> modelList;
    QActionGroup* switchActionGroup;
    QAction* exitAction;
    QAction* geoEditAction;
    QAction* settingsAction;
    QAction* chatAction;
    QAction* aboutAction;

    // configurations
    ModelCatalog& catalog;
    SessionAdapter& adapter;
};

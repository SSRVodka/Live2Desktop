#pragma once
#include <QDialog>
#include <QListWidget>
#include <QHash>
#include <QTextEdit>
#include <QToolButton>

class SessionAdapter;
class Transcript;
class QLabel;
class QShortcut;
class ChatBox final : public QDialog {
    Q_OBJECT
  public:
    explicit ChatBox(SessionAdapter& adapter, QWidget* parent = nullptr);
    void setCharacter(const QString& name);
    void reloadShortcuts();
    QTextEdit* inputEdit;
    QToolButton *sendBtn, *recordBtn;

  protected:
    bool eventFilter(QObject*, QEvent*) override;
    void hideEvent(QHideEvent*) override;
    void resizeEvent(QResizeEvent*) override;

  private:
    void refresh();
    void switchConversation();
    void manageConversations();
    void newConversation();
    void restyle();
    void updateComposer();
    void updateSuggestions();
    void applySuggestion();
    void updateTitle();
    void send();
    void attach();
    void saveGeometrySetting();
    SessionAdapter& adapter;
    Transcript* transcript;
    QLabel *title, *status, *notice, *thumbnail, *emptyTitle, *emptyText, *emblem;
    QWidget *empty, *attachmentBar;
    QListWidget* commandPopup = nullptr;
    QToolButton *conversationsButton, *menuButton, *attachButton, *removeButton;
    struct Draft {
        QString text;
        QByteArray image;
    };
    QHash<QString, Draft> drafts;
    QString conversationId;
    QByteArray attachment;
    QString character;
    bool composing = false;
    bool ctrlEnter = false;
    QShortcut *newChatKey = nullptr, *attachKey;
};

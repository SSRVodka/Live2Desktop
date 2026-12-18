#pragma once
#include <QDialog>
#include <QHash>
#include <QTextEdit>
#include <QToolButton>

class SessionAdapter;
class Transcript;
class QLabel;
class QAction;
class ChatBox final : public QDialog {
    Q_OBJECT
  public:
    explicit ChatBox(SessionAdapter& adapter, QWidget* parent = nullptr);
    void setCharacter(const QString& name);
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
    void updateTitle();
    void send();
    void attach();
    void saveGeometrySetting();
    SessionAdapter& adapter;
    Transcript* transcript;
    QLabel *title, *status, *notice, *thumbnail, *emptyTitle, *emptyText, *emblem;
    QWidget *empty, *attachmentBar;
    QToolButton *conversationsButton, *menuButton, *attachButton, *removeButton;
    QAction* clear;
    struct Draft {
        QString text;
        QByteArray image;
    };
    QHash<QString, Draft> drafts;
    QString conversationId;
    QByteArray attachment;
    QString character;
    bool composing = false;
};

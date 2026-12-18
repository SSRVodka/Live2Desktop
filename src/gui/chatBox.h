#pragma once
#include <QDialog>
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
    void setCharacter(const QString& name, const QImage& portrait = {});
    QTextEdit* inputEdit;
    QToolButton *sendBtn, *recordBtn;

  protected:
    bool eventFilter(QObject*, QEvent*) override;
    void hideEvent(QHideEvent*) override;
    void resizeEvent(QResizeEvent*) override;

  private:
    void refresh();
    void restyle();
    void updateComposer();
    void updateTitle();
    void send();
    void attach();
    void saveGeometrySetting();
    SessionAdapter& adapter;
    Transcript* transcript;
    QLabel *avatar, *title, *status, *notice, *thumbnail, *emptyTitle, *emptyText, *emblem;
    QWidget *empty, *attachmentBar;
    QToolButton *menuButton, *attachButton, *removeButton;
    QAction* clear;
    QByteArray attachment;
    QString character;
    QImage portrait;
    bool composing = false;
};

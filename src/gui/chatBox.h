#pragma once
#include <QDialog>
#include "ui_chatBox.h"

class SessionAdapter;
class MessageBubble;
class QVBoxLayout;

class ChatBox final : public QDialog, public Ui::ChatBox {
    Q_OBJECT
  public:
    ChatBox(SessionAdapter& adapter, QWidget* parent);

  private slots:
    void on_sendBtn_clicked();
    void on_configBtn_clicked();
    void on_recordBtn_clicked();

  private:
    void refresh();
    void updateSendButton();
    MessageBubble* append(const QString& text, const QString& role);
    SessionAdapter& adapter;
    QVBoxLayout* messages;
    MessageBubble* pending = nullptr;
    size_t displayed = 0;
    QByteArray attachment;
};

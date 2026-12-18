#pragma once
#include <QListView>
#include "agent/session.h"

class ChatModel;
class BubbleDelegate;

class Transcript final : public QListView {
  public:
    Transcript(const agent::Session&, QWidget* parent);
    void sync();
    void restyle();

  protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void resizeEvent(QResizeEvent*) override;

  private:
    const agent::Session& session;
    ChatModel* rows;
    BubbleDelegate* bubbles;
    bool dragging = false, following = true;
    void copy(bool whole);
};

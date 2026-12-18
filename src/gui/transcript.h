#pragma once
#include <QListView>
#include "agent/session.h"

class ChatModel;
class BubbleDelegate;

class Transcript final : public QListView {
  public:
    explicit Transcript(QWidget* parent);
    void sync(const agent::SessionState&);
    void restyle();

  protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void resizeEvent(QResizeEvent*) override;

  private:
    ChatModel* rows;
    BubbleDelegate* bubbles;
    bool dragging = false, following = true;
    void copy(bool whole);
};

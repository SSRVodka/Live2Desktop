#pragma once
#include <QObject>
#include <QRect>
#include <QTimer>
#include <QJsonObject>
#include <functional>

class QLocalSocket;
class QWidget;
class PlatformWindowManager final : public QObject {
  public:
    void attach(QWidget*);
    void edit(bool active);
    void save();
    void beforeClose(std::function<void()>);
    bool isHyprland() const { return !directory.isEmpty(); }
    static QRect visible(QRect desired, const QRect& work);

  private:
    bool eventFilter(QObject*, QEvent*) override;
    void subscribe();
    void schedule(int delay);
    void query();
    void request(const QByteArray&, std::function<void(QByteArray)>);
    void reconcile(QJsonObject window, QByteArray monitors);
    void finish(bool retry = false);
    QWidget* widget = nullptr;
    QLocalSocket* events = nullptr;
    QTimer delay, sampling;
    QString directory;
    std::function<void()> closing;
    bool restoring = true, editing = false, busy = false, dirty = false;
    int attempts = 0;
    QRect target;
    QString targetAddress;
};

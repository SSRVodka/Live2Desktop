#pragma once
#include <QKeySequence>
#include <QObject>
#include <memory>

class GlobalHotKeyHandler final : public QObject {
    Q_OBJECT
  public:
    explicit GlobalHotKeyHandler(QObject* parent = nullptr);
    ~GlobalHotKeyHandler() override;
    static bool available();
    static bool supported(const QKeySequence& sequence);
    bool bind(const QKeySequence& sequence);

  signals:
    void hotKeyActivate();

  private:
    struct Binding;
    std::unique_ptr<Binding> binding;
};

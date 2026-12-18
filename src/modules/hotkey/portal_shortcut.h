#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QKeySequence>
#include <QObject>

class PortalShortcut final : public QObject {
    Q_OBJECT
  public:
    explicit PortalShortcut(const QKeySequence& key);
    ~PortalShortcut() override;
    bool active() const { return registered; }

  signals:
    void activated();
    void failed();

  private slots:
    void response(uint code, const QVariantMap& result, const QDBusMessage& message);
    void activation(const QDBusObjectPath& handle, const QString& id, qulonglong, const QVariantMap&);
    void closed(const QVariantMap&);

  private:
    void request(const QString& method, QVariantList args, QVariantMap options);
    void close();
    void fail();

    QDBusConnection bus;
    QString pending, session, preferred, temporaryEntry;
    bool registered = false;
    bool stopped = false;
};

#pragma once
#include <QColor>
#include <QMap>
#include <QObject>

class QMenu;

struct Theme {
    QString name;
    QColor background, surface, text, secondaryText, accent, userBubble, assistantBubble, border, error;
    int radius = 16, fontSize = 15;
    QColor onAccent() const;
};

class ThemeManager final : public QObject {
    Q_OBJECT
  public:
    static ThemeManager& instance();
    const Theme& current() const { return selected; }
    void addMenu(QMenu* parent);
    void select(const QString& name);
    bool importFile(const QString& path);
    bool exportFile(const QString& path) const;
    void restore();
  signals:
    void changed();

  private:
    QMap<QString, Theme> themes;
    Theme selected;
    ThemeManager();
    void apply(const Theme&);
};

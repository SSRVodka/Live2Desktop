#pragma once
#include <QKeySequence>

class GlobalHotKeyHandler;
class QWidget;

struct Shortcuts {
    QKeySequence newChat{Qt::CTRL | Qt::Key_N};
    QKeySequence attach{Qt::CTRL | Qt::Key_O};
    QKeySequence record{Qt::CTRL | Qt::SHIFT | Qt::Key_R};
    bool ctrlEnter = false;

    static Shortcuts load();
    static bool edit(QWidget* parent, GlobalHotKeyHandler* recorder);
};

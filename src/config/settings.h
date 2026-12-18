#pragma once
#include "agent/config.h"
#include <QString>
class QWidget;
namespace settings {
QString path();
QString read();
void save(const QString& text);
ModuleConfig load(QString& warning);
void edit(QWidget* owner);
} // namespace settings

#pragma once

#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>

namespace paths {
#ifdef Q_OS_WIN
inline QString configDir() { return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation); }
inline QString dataDir() { return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation); }
inline QString stateDir() { return dataDir(); }
inline QString runtimeDir() { return dataDir(); }
#else
inline QString xdgDir(const char* variable, const char* fallback) {
    auto root = qEnvironmentVariable(variable);
    if (!root.startsWith('/'))
        root = QDir::homePath() + fallback;
    return QDir(root).filePath(QCoreApplication::applicationName());
}
inline QString configDir() { return xdgDir("XDG_CONFIG_HOME", "/.config"); }
inline QString dataDir() { return xdgDir("XDG_DATA_HOME", "/.local/share"); }
inline QString stateDir() { return xdgDir("XDG_STATE_HOME", "/.local/state"); }
inline QString runtimeDir() {
    const auto configured = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!configured.isEmpty() && !configured.startsWith('/'))
        return stateDir();
    const auto root = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return root.startsWith('/') ? QDir(root).filePath(QCoreApplication::applicationName()) : stateDir();
}
#endif
inline QSettings state() { return QSettings(stateDir() + "/state.ini", QSettings::IniFormat); }
inline QString modelOverride(const QString& name) { return dataDir() + "/models/" + name + ".model3.json"; }
} // namespace paths

#pragma once
#include "config/paths.h"
#include <QTemporaryDir>

// Keep every desktop test away from the user's profile.
struct TestProfile : QTemporaryDir {
    TestProfile() {
        if (!isValid())
            return;
#ifdef Q_OS_WIN
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setApplicationName(QDir(path()).dirName());
#else
        qputenv("XDG_CONFIG_HOME", filePath("config").toUtf8());
        qputenv("XDG_DATA_HOME", filePath("data").toUtf8());
        qputenv("XDG_STATE_HOME", filePath("state").toUtf8());
#endif
    }
#ifdef Q_OS_WIN
    ~TestProfile() {
        for (const auto& root : {paths::configDir(), paths::dataDir()})
            if (isValid() && root.endsWith("/qttest/" + QDir(path()).dirName()))
                QDir(root).removeRecursively();
    }
#endif
};

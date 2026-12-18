#pragma once
#include <nlohmann/json.hpp>
#include <QFile>
#include <QSaveFile>
#include <stdexcept>

inline nlohmann::json readJson(const std::string& path) {
    QFile file(QString::fromStdString(path));
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read " + path);
    return nlohmann::json::parse(file.readAll().toStdString());
}

inline bool writeJson(const std::string& path, const nlohmann::json& root) {
    QSaveFile file(QString::fromStdString(path));
    const auto text = root.dump(4) + "\n";
    return file.open(QIODevice::WriteOnly) &&
           file.write(text.data(), text.size()) == qint64(text.size()) && file.commit();
}

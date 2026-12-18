#pragma once
#include <QtTest/QTest>
#include "modules/stt/client.h"

class TestSTT : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void testNoServer();
    void testNormal();
    void testRecorder();
private:
    void recognize(const std::string& path, bool valid);
    STT::Client client;
};

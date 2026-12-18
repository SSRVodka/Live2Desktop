#include "gui/animeWidget.h"
#include "drivers/cubismEngine.h"
#include "drivers/resourceLoader.h"
#include "utils/logger.h"
#include <AppOpenGLWrapper.hpp>
#include <QMouseEvent>

AnimeWidget::AnimeWidget(QWidget* parent) : QOpenGLWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground);
    auto surface = format();
    surface.setAlphaBufferSize(8);
    setFormat(surface);
    startTimer(25);
}

AnimeWidget::~AnimeWidget() { cleanup(); }

void AnimeWidget::cleanup() {
    if (!engine) return;
    disconnect(context(), nullptr, this, nullptr);
    makeCurrent();
    engine.reset();
    doneCurrent();
}

void AnimeWidget::initializeGL() {
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, &AnimeWidget::cleanup);
    APP_CALL_GLFUNC initializeOpenGLFunctions();
    engine = createCubismEngine();
    resizeGL(width(), height());
    if (!engine->load(resourceLoader::get_instance().getCurrentModelName().toStdString()))
        stdLogger.Exception("Failed to load the selected avatar");
    clock.start();
}

bool AnimeWidget::switchModel(const std::string& name) {
    if (!engine) return false;
    makeCurrent();
    const bool loaded = engine->load(name);
    doneCurrent();
    return loaded;
}

AvatarCapabilities AnimeWidget::capabilities() const {
    return engine ? engine->capabilities() : AvatarCapabilities{};
}

bool AnimeWidget::startLipSync(const std::string& path) {
    return speech.Start(path);
}

void AnimeWidget::paintGL() {
    const float elapsed = clock.restart() / 1000.f;
    speech.Update(elapsed);
    engine->draw(qMin(elapsed, 0.1f), speech.GetRms());
}

void AnimeWidget::resizeGL(int w, int h) {
    if (w > 0 && h > 0)
        engine->resize(qRound(w*devicePixelRatioF()), qRound(h*devicePixelRatioF()));
}

void AnimeWidget::mousePressEvent(QMouseEvent*) { dragging = false; }

void AnimeWidget::mouseMoveEvent(QMouseEvent* e) {
    if (!engine || !e->buttons()) return;
    dragging = true;
    const float scale = qMax(1, qMax(width(),height()));
    engine->look((2.f*e->x()-width())/scale, (height()-2.f*e->y())/scale);
}

void AnimeWidget::mouseReleaseEvent(QMouseEvent*) {
    if (!engine) return;
    engine->look(0,0);
    if (!dragging) engine->tap();
}

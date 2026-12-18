#include "gui/animeWidget.h"
#include "drivers/cubismEngine.h"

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
    if (!engine->load(selected)) stdLogger.Exception("Failed to load the selected avatar");
    applied.clear();
    clock.start();
}

bool AnimeWidget::switchModel(const std::string& name, const AvatarEngine::Commit& commit) {
    if (!engine) return false;
    makeCurrent();
    const bool loaded = engine->load(name, commit);
    doneCurrent();
    if (loaded) {
        selected = name;
        applied.clear();
    }
    return loaded;
}

AvatarCapabilities AnimeWidget::capabilities() const {
    return engine ? engine->capabilities() : AvatarCapabilities{};
}



void AnimeWidget::paintGL() {
    const float elapsed = clock.restart() / 1000.f;
    if (cue != applied) {
        applied = cue;
        if (!engine->expression(cue) && cue != "idle") engine->expression("idle");
    }
    engine->draw(qMin(elapsed, 0.1f), speech);
}

void AnimeWidget::resizeGL(int w, int h) {
    if (w > 0 && h > 0) engine->resize(qRound(w * devicePixelRatioF()), qRound(h * devicePixelRatioF()));
}

void AnimeWidget::mousePressEvent(QMouseEvent*) { dragging = false; }

void AnimeWidget::mouseMoveEvent(QMouseEvent* e) {
    if (!engine || !e->buttons()) return;
    dragging = true;
    const float scale = qMax(1, qMax(width(), height()));
    engine->look((2.f * e->x() - width()) / scale, (height() - 2.f * e->y()) / scale);
}

void AnimeWidget::mouseReleaseEvent(QMouseEvent*) {
    if (!engine) return;
    engine->look(0, 0);
    if (!dragging) engine->tap();
}

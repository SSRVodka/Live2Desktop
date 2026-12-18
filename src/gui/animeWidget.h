#pragma once
#include <QElapsedTimer>
#include <QOpenGLWidget>
#include <memory>
#include "core/avatar.h"


class AnimeWidget : public QOpenGLWidget {
    Q_OBJECT
  public:
    explicit AnimeWidget(QWidget* parent = nullptr);
    ~AnimeWidget() override;
    void initialModel(const std::string& name) { selected = name; }
    bool switchModel(const std::string& name, const AvatarEngine::Commit& commit = {});
    void setExpression(std::string name) { cue = std::move(name); }
    void setLipSync(float rms) { speech=rms; }
    void stopLipSync() { speech = {}; }
    AvatarCapabilities capabilities() const;

  protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int width, int height) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void timerEvent(QTimerEvent*) override { update(); }

  private:
    void cleanup();
    std::string selected, cue = "idle", applied;
    QElapsedTimer clock;
    std::optional<float> speech;
    std::unique_ptr<AvatarEngine> engine;
    bool dragging = false;
};

#include "drivers/cubismEngine.h"
#include "drivers/allocator.h"
#include "drivers/model.h"
#include "drivers/modelParameters.h"
#include "drivers/resourceLoader.h"
#include "drivers/tools.h"
#include "utils/logger.h"
#include <Rendering/OpenGL/CubismOffscreenManager_OpenGLES2.hpp>

namespace {
using namespace Csm;

class CubismEngine final : public AvatarEngine {
    Allocator allocator;
    CubismFramework::Option options{};
    std::unique_ptr<Model> model;
    int width = 1;
    int height = 1;

  public:
    CubismEngine() {
        options.LogFunction = ToolFunctions::PrintMessage;
        options.LoggingLevel = CubismLoggingLevel;
        options.LoadFileFunction = ToolFunctions::LoadFileAsBytes;
        options.ReleaseBytesFunction = ToolFunctions::ReleaseBytes;
        CubismFramework::StartUp(&allocator, &options);
        CubismFramework::Initialize();
    }

    ~CubismEngine() override {
        model.reset();
        Rendering::CubismOffscreenManager_OpenGLES2::ReleaseInstance();
        CubismFramework::Dispose();
        CubismFramework::CleanUp();
    }

    bool load(const std::string& name, const Commit& commit) override {
        auto candidate = std::make_unique<Model>();
        const auto dir = RESOURCE_ROOT_DIR + name + "/";
        if (!candidate->LoadAssets(dir.c_str(), modelMetadata(name).c_str(), width, height)) return false;
        if (commit && !commit()) return false;
        model = std::move(candidate);
        return true;
    }

    AvatarCapabilities capabilities() const override {
        return model ? model->capabilities() : AvatarCapabilities{};
    }

    void resize(int w, int h) override {
        width = w;
        height = h;
        if (model) model->SetRenderTargetSize(width, height);
    }

    void draw(float seconds, std::optional<float> speechRms) override {
        APP_CALL_GLFUNC glViewport(0, 0, width, height);
        APP_CALL_GLFUNC glClearColor(0, 0, 0, 0);
        APP_CALL_GLFUNC glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (!model) return;

        auto* targets = Rendering::CubismOffscreenManager_OpenGLES2::GetInstance();
        targets->BeginFrameProcess();
        CubismMatrix44 projection;
        if (model->GetModel()->GetCanvasWidth() > 1 && width < height) {
            model->GetModelMatrix()->SetWidth(2);
            projection.Scale(1, float(width) / height);
        } else {
            projection.Scale(float(height) / width, 1);
        }
        model->Update(seconds, speechRms);
        model->Draw(projection);
        targets->EndFrameProcess();
        targets->ReleaseStaleRenderTextures();
    }

    void look(float x, float y) override {
        if (model) model->SetDragging(x, y);
    }

    bool expression(const std::string& name) override {
        return model && model->SetExpression(name.c_str());
    }

    void tap() override {
        const auto actions = capabilities();
        if (actions.expressions && (!actions.tapMotions || rand() % 2))
            model->SetRandomExpression();
        else if (actions.tapMotions)
            model->StartRandomMotion(ModelParameters::MotionGroupTapBody, ModelParameters::PriorityNormal);
    }
};
} // namespace

std::unique_ptr<AvatarEngine> createCubismEngine() { return std::make_unique<CubismEngine>(); }

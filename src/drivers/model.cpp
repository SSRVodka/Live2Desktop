#include "Motion/CubismBreathUpdater.hpp"
#include "Motion/CubismLookUpdater.hpp"
#include "Motion/CubismExpressionUpdater.hpp"
#include "Motion/CubismEyeBlinkUpdater.hpp"
#include "Motion/CubismLipSyncUpdater.hpp"
#include "Motion/CubismPhysicsUpdater.hpp"
#include "Motion/CubismPoseUpdater.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <memory>

#include <Id/CubismIdManager.hpp>
#include <Motion/CubismMotion.hpp>
#include <Motion/CubismMotionQueueEntry.hpp>
#include <Physics/CubismPhysics.hpp>
#include <Rendering/OpenGL/CubismRenderer_OpenGLES2.hpp>
#include <Utils/CubismString.hpp>

#include <CubismDefaultParameterId.hpp>
#include <CubismModelSettingJson.hpp>

#include "drivers/model.h"
#include "drivers/modelParameters.h"
#include "drivers/textureManager.h"
#include "drivers/tools.h"

#include "utils/consts.h"
#include "utils/logger.h"

using namespace Live2D::Cubism::Framework;
using namespace Live2D::Cubism::Framework::DefaultParameterId;
using namespace ModelParameters;

Model::Model() : CubismUserModel(), _modelSetting(nullptr) {

    _idParamAngleX = CubismFramework::GetIdManager()->GetId(ParamAngleX);
    _idParamAngleY = CubismFramework::GetIdManager()->GetId(ParamAngleY);
    _idParamAngleZ = CubismFramework::GetIdManager()->GetId(ParamAngleZ);
    _idParamBodyAngleX = CubismFramework::GetIdManager()->GetId(ParamBodyAngleX);
    _idParamEyeBallX = CubismFramework::GetIdManager()->GetId(ParamEyeBallX);
    _idParamEyeBallY = CubismFramework::GetIdManager()->GetId(ParamEyeBallY);
}

Model::~Model() {

    ReleaseMotions();
    ReleaseExpressions();
    delete _modelSetting;
}

bool Model::LoadAssets(const char* dir, const char* fileName, int width, int height) {
    _modelHomeDir = dir;

    csmSizeInt size;
    const csmString path = csmString(dir) + fileName;

    csmByte* buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
    if (buffer == nullptr) return false;

    const auto data = nlohmann::json::parse(buffer, buffer + size, nullptr, false);
    ToolFunctions::ReleaseBytes(buffer);
    if (!data.is_object() || !data.contains("FileReferences") || !data["FileReferences"].is_object() ||
        !data["FileReferences"].contains("Moc") || !data["FileReferences"]["Moc"].is_string() ||
        !data["FileReferences"].contains("Textures") || !data["FileReferences"]["Textures"].is_array() ||
        data["FileReferences"]["Textures"].empty() ||
        !std::all_of(data["FileReferences"]["Textures"].begin(), data["FileReferences"]["Textures"].end(),
                     [](const auto& item) { return item.is_string() && item != ""; })) {
        return false;
    }
    // Cubism rejects Unicode escapes and expects a comma or newline after numeric tokens.
    const auto utf8 = data.dump(2) + "\n";
    auto setting = std::make_unique<CubismModelSettingJson>(
        reinterpret_cast<const csmByte*>(utf8.data()), static_cast<csmSizeInt>(utf8.size()));
    if (!setting->IsValid() || !SetupModel(setting.release())) return false;

    CreateRenderer(width, height);
    return SetupTextures();
}

AvatarCapabilities Model::capabilities() const {
    return {_expressions.GetSize() != 0, _modelSetting->GetMotionCount(MotionGroupTapBody) > 0};
}

float Model::Speech::GetParameter() {
    // CubismLipSyncUpdater applies a fixed weight of 0.8.
    return amplitude.value_or(motion.GetRms()) * (LIP_SYNC_RMS_WEIGHT / 0.8f);
}

bool Model::SetupModel(ICubismModelSetting* setting) {
    _updating = true;
    _initialized = false;

    _modelSetting = setting;

    csmByte* buffer;
    csmSizeInt size;

    /* Cubism Model */
    if (strcmp(_modelSetting->GetModelFileName(), "") != 0) {
        csmString path = _modelSetting->GetModelFileName();
        path = _modelHomeDir + path;

        buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
        if (buffer == nullptr) return false;

        LoadModel(buffer, size, true);
        ToolFunctions::ReleaseBytes(buffer);
    }

    if (!_model) return false;

    /* Expression */
    if (_modelSetting->GetExpressionCount() > 0) {
        const csmInt32 count = _modelSetting->GetExpressionCount();
        for (csmInt32 i = 0; i < count; i++) {
            csmString name = _modelSetting->GetExpressionName(i);
            csmString path = _modelSetting->GetExpressionFileName(i);
            path = _modelHomeDir + path;

            buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
            if (buffer == nullptr) return false;

            ACubismMotion* motion = LoadExpression(buffer, size, name.GetRawString());

            if (_expressions[name] != nullptr) {
                ACubismMotion::Delete(_expressions[name]);
                _expressions[name] = nullptr;
            }
            _expressions[name] = motion;

            ToolFunctions::ReleaseBytes(buffer);
        }
    }

    /* Physics */
    if (strcmp(_modelSetting->GetPhysicsFileName(), "") != 0) {
        csmString path = _modelSetting->GetPhysicsFileName();
        path = _modelHomeDir + path;

        buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
        if (buffer) {
            LoadPhysics(buffer, size);
            ToolFunctions::ReleaseBytes(buffer);
        }
    }

    /* Pose */
    if (strcmp(_modelSetting->GetPoseFileName(), "") != 0) {
        csmString path = _modelSetting->GetPoseFileName();
        path = _modelHomeDir + path;

        buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
        if (buffer) {
            LoadPose(buffer, size);
            ToolFunctions::ReleaseBytes(buffer);
        }
    }

    /* EyeBlink */
    if (_modelSetting->GetEyeBlinkParameterCount() > 0) {
        _eyeBlink = CubismEyeBlink::Create(_modelSetting);
    }

    /* Breath */
    {
        _breath = CubismBreath::Create();

        csmVector<CubismBreath::BreathParameterData> breathParameters;

        breathParameters.PushBack(
            CubismBreath::BreathParameterData(_idParamAngleX, 0.0f, 15.0f, 6.5345f, 0.5f));
        breathParameters.PushBack(
            CubismBreath::BreathParameterData(_idParamAngleY, 0.0f, 8.0f, 3.5345f, 0.5f));
        breathParameters.PushBack(
            CubismBreath::BreathParameterData(_idParamAngleZ, 0.0f, 10.0f, 5.5345f, 0.5f));
        breathParameters.PushBack(
            CubismBreath::BreathParameterData(_idParamBodyAngleX, 0.0f, 4.0f, 15.5345f, 0.5f));
        breathParameters.PushBack(CubismBreath::BreathParameterData(
            CubismFramework::GetIdManager()->GetId(ParamBreath), 0.5f, 0.5f, 3.2345f, 0.5f));

        _breath->SetParameters(breathParameters);
    }

    /* UserData */
    if (strcmp(_modelSetting->GetUserDataFile(), "") != 0) {
        csmString path = _modelSetting->GetUserDataFile();
        path = _modelHomeDir + path;
        buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
        if (buffer) {
            LoadUserData(buffer, size);
            ToolFunctions::ReleaseBytes(buffer);
        }
    }

    /* EyeBlinkIds */
    {
        csmInt32 eyeBlinkIdCount = _modelSetting->GetEyeBlinkParameterCount();
        for (csmInt32 i = 0; i < eyeBlinkIdCount; ++i) {
            _eyeBlinkIds.PushBack(_modelSetting->GetEyeBlinkParameterId(i));
        }
    }

    /* LipSyncIds */
    {
        csmInt32 lipSyncIdCount = _modelSetting->GetLipSyncParameterCount();
        for (csmInt32 i = 0; i < lipSyncIdCount; ++i) {
            _lipSyncIds.PushBack(_modelSetting->GetLipSyncParameterId(i));
        }
    }

    if (!_model || !_modelMatrix) return false;
    _updateScheduler.AddUpdatableList(CSM_NEW CubismExpressionUpdater(*_expressionManager));
    if (_physics) _updateScheduler.AddUpdatableList(CSM_NEW CubismPhysicsUpdater(*_physics));
    if (_pose) _updateScheduler.AddUpdatableList(CSM_NEW CubismPoseUpdater(*_pose));
    if (_eyeBlink)
        _updateScheduler.AddUpdatableList(CSM_NEW CubismEyeBlinkUpdater(_motionUpdated, *_eyeBlink));
    _updateScheduler.AddUpdatableList(CSM_NEW CubismBreathUpdater(*_breath));
    _updateScheduler.AddUpdatableList(CSM_NEW CubismLipSyncUpdater(_lipSyncIds, speech));

    // Look
    {
        _look = CubismLook::Create();

        csmVector<CubismLook::LookParameterData> lookParameters;

        lookParameters.PushBack(CubismLook::LookParameterData(_idParamAngleX, 30.0f));
        lookParameters.PushBack(CubismLook::LookParameterData(_idParamAngleY, 0.0f, 30.0f));
        lookParameters.PushBack(CubismLook::LookParameterData(_idParamAngleZ, 0.0f, 0.0f, -30.0f));
        lookParameters.PushBack(CubismLook::LookParameterData(_idParamBodyAngleX, 10.0f));
        lookParameters.PushBack(CubismLook::LookParameterData(_idParamEyeBallX, 1.0f));
        lookParameters.PushBack(CubismLook::LookParameterData(_idParamEyeBallY, 0.0f, 1.0f));

        _look->SetParameters(lookParameters);

        CubismLookUpdater* look = CSM_NEW CubismLookUpdater(*_look, *_dragManager);
        _updateScheduler.AddUpdatableList(look);
    }

    _updateScheduler.SortUpdatableList();

    /* Layout */
    csmMap<csmString, csmFloat32> layout;
    _modelSetting->GetLayoutMap(layout);
    _modelMatrix->SetupFromLayout(layout);

    _model->SaveParameters();

    for (csmInt32 i = 0; i < _modelSetting->GetMotionGroupCount(); i++) {
        const csmChar* group = _modelSetting->GetMotionGroupName(i);
        PreloadMotionGroup(group);
    }

    _motionManager->StopAllMotions();

    _updating = false;
    _initialized = true;
    return true;
}

void Model::PreloadMotionGroup(const csmChar* group) {
    const csmInt32 count = _modelSetting->GetMotionCount(group);

    for (csmInt32 i = 0; i < count; i++) {
        // ex) idle_0
        csmString name = Utils::CubismString::GetFormatedString("%s_%d", group, i);
        csmString path = _modelSetting->GetMotionFileName(group, i);
        path = _modelHomeDir + path;

        csmByte* buffer;
        csmSizeInt size;
        buffer = ToolFunctions::LoadFileAsBytes(path.GetRawString(), &size);
        if (buffer) {
            CubismMotion* tmpMotion =
                static_cast<CubismMotion*>(LoadMotion(buffer, size, name.GetRawString()));
            if (!tmpMotion) {
                ToolFunctions::ReleaseBytes(buffer);
                continue;
            }
            csmFloat32 fadeTime = _modelSetting->GetMotionFadeInTimeValue(group, i);
            if (fadeTime >= 0.0f) {
                tmpMotion->SetFadeInTime(fadeTime);
            }

            fadeTime = _modelSetting->GetMotionFadeOutTimeValue(group, i);
            if (fadeTime >= 0.0f) {
                tmpMotion->SetFadeOutTime(fadeTime);
            }
            tmpMotion->SetEffectIds(_eyeBlinkIds, _lipSyncIds);

            if (_motions[name] != nullptr) {
                ACubismMotion::Delete(_motions[name]);
            }
            _motions[name] = tmpMotion;

            ToolFunctions::ReleaseBytes(buffer);
        }
    }
}

void Model::ReleaseMotions() {
    for (csmMap<csmString, ACubismMotion*>::const_iterator iter = _motions.Begin(); iter != _motions.End();
         ++iter) {
        ACubismMotion::Delete(iter->Second);
    }

    _motions.Clear();
}

void Model::ReleaseExpressions() {
    for (csmMap<csmString, ACubismMotion*>::const_iterator iter = _expressions.Begin();
         iter != _expressions.End(); ++iter) {
        ACubismMotion::Delete(iter->Second);
    }

    _expressions.Clear();
}

void Model::Update(float deltaTimeSeconds, std::optional<float> speechRms) {
    if (speechRms && !speech.amplitude) speech.motion = {};
    speech.amplitude = speechRms;
    _motionUpdated = false;
    _model->LoadParameters(); /* Load last saved state. */
    if (_motionManager->IsFinished()) {
        /* If there is no motion playback, playback is performed at random
         * from among the standby motions. */
        StartRandomMotion(MotionGroupIdle, PriorityIdle);
    } else {
        _motionUpdated = _motionManager->UpdateMotion(_model, deltaTimeSeconds); // モーションを更新
    }
    _model->SaveParameters(); /* Save the state of the model. */
    /* --------------- */

    _opacity = _model->GetModelOpacity();
    _updateScheduler.OnLateUpdate(_model, deltaTimeSeconds);
    _model->Update();
}

void Model::StartRandomMotion(const csmChar* group, csmInt32 priority) {
    const auto count = _modelSetting->GetMotionCount(group);
    if (count == 0) return;
    const auto no = rand() % count;
    const auto name = Utils::CubismString::GetFormatedString("%s_%d", group, no);
    auto* motion = _motions[name];
    if (!motion || !_motionManager->ReserveMotion(priority)) return;

    csmString voice = _modelSetting->GetMotionSoundFileName(group, no);
    if (!speech.amplitude && voice.GetLength() > 0) speech.motion.Start((_modelHomeDir + voice).GetRawString());
    _motionManager->StartMotionPriority(motion, false, priority);
}

void Model::Draw(CubismMatrix44& matrix) {
    if (_model == nullptr) return;

    matrix.MultiplyByMatrix(_modelMatrix);

    GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->SetMvpMatrix(&matrix);

    GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->DrawModel();
}

bool Model::SetExpression(const csmChar* expressionID) {
    if (!_expressions.IsExist(expressionID)) return false;
    ACubismMotion* motion = _expressions[expressionID];

    if (motion != nullptr) {
        _expressionManager->StartMotion(motion, false);
    }
    return motion != nullptr;
}

void Model::SetRandomExpression() {
    if (_expressions.GetSize() == 0) return;

    csmInt32 no = rand() % _expressions.GetSize();
    csmMap<csmString, ACubismMotion*>::const_iterator map_ite;
    csmInt32 i = 0;
    for (map_ite = _expressions.Begin(); map_ite != _expressions.End(); map_ite++) {
        if (i == no) {
            csmString name = (*map_ite).First;
            SetExpression(name.GetRawString());
            return;
        }
        i++;
    }
}

bool Model::SetupTextures() {
    for (csmInt32 i = 0; i < _modelSetting->GetTextureCount(); ++i) {
        const auto path = _modelHomeDir + _modelSetting->GetTextureFileName(i);
        const auto texture = textures.CreateTextureFromPngFile(path.GetRawString());
        if (!texture) return false;
        GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->BindTexture(i, texture);
    }

#ifdef PREMULTIPLIED_ALPHA_ENABLE
    GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->IsPremultipliedAlpha(true);
#else
    GetRenderer<Rendering::CubismRenderer_OpenGLES2>()->IsPremultipliedAlpha(false);
#endif
    return true;
}

void Model::MotionEventFired(const csmString& eventValue) {
    CubismLogInfo("%s is fired on Model!!", eventValue.GetRawString());
}

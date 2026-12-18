/**
 * @file model.h
 * @brief A source file defining the Live2D model.
 *
 * @author SSRVodka
 * @date   Feb 12, 2024
 */

#pragma once

#include <Model/CubismUserModel.hpp>

#include <CubismFramework.hpp>
#include <ICubismModelSetting.hpp>

#include "drivers/wavFileHandler.h"
#include "drivers/textureManager.h"
#include "core/avatar.h"
#include <Motion/IParameterProvider.hpp>

class Model final : public Csm::CubismUserModel {
  public:
    Model();
    ~Model() override;
    bool LoadAssets(const char* dir, const char* metadataPath, int width, int height);
    AvatarCapabilities capabilities() const;
    void Update(float seconds, std::optional<float> speechRms);
    void Draw(Csm::CubismMatrix44& matrix);
    void StartRandomMotion(const Csm::csmChar* group, Csm::csmInt32 priority);
    void SetRandomExpression();

    bool SetExpression(const Csm::csmChar* expressionID);

  private:
    void MotionEventFired(const Csm::csmString& eventValue) override;
    bool SetupModel(Csm::ICubismModelSetting* setting);
    bool SetupTextures();
    void PreloadMotionGroup(const Csm::csmChar* group);
    void ReleaseMotions();
    void ReleaseExpressions();

    Csm::ICubismModelSetting* _modelSetting; /**< Model Setting Information. */
    Csm::csmString _modelHomeDir;            /**< Directory where model settings are located. */
    Csm::csmVector<Csm::CubismIdHandle>
        _eyeBlinkIds; /**< Parameter ID for blink function set in the model. */
    Csm::csmVector<Csm::CubismIdHandle>
        _lipSyncIds; /**< Parameter ID for lip-sync function set in the model. */
    Csm::csmMap<Csm::csmString, Csm::ACubismMotion*> _motions;     /**< List of loaded motions. */
    Csm::csmMap<Csm::csmString, Csm::ACubismMotion*> _expressions; /**< List of loaded expressions. */
    const Csm::CubismId* _idParamAngleX;                           /**< Parameter ID: ParamAngleX. */
    const Csm::CubismId* _idParamAngleY;                           /**< Parameter ID: ParamAngleY. */
    const Csm::CubismId* _idParamAngleZ;                           /**< Parameter ID: ParamAngleZ. */
    const Csm::CubismId* _idParamBodyAngleX;                       /**< Parameter ID: ParamBodyAngleX. */
    const Csm::CubismId* _idParamEyeBallX;                         /**< Parameter ID: ParamEyeBallX. */
    const Csm::CubismId* _idParamEyeBallY;                         /**< Parameter ID: ParamEyeBallY. */

    bool _motionUpdated = false;
    TextureManager textures;
    struct Speech : Csm::IParameterProvider {
        WavFileHandler motion;
        std::optional<float> amplitude;
        bool Update(float seconds) override { return motion.Update(seconds); }
        float GetParameter() override;
    } speech;
};

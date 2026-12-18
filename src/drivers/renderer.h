/**
 * @file renderer.h
 * @brief A source file defining the renderer for the application.
 * 
 * @author SSRVodka
 * @date   Feb 12, 2024
 */

#pragma once

#include <AppOpenGLWrapper.hpp>
#include <CubismFramework.hpp>

#include <Math/CubismMatrix44.hpp>
#include <Math/CubismViewMatrix.hpp>

class TouchManager;
class Model;

/**
 * @class Renderer
 * @brief Rendering class
 */
class Renderer {
public:

    Renderer();
    ~Renderer();

    void Initialize();

    void Render();

    /**
     * @brief Called when touched.
     *
     * @param[in] pointX    Screen X-coordinate
     * @param[in] pointY    Screen Y-coordinate
     */
    void OnTouchesBegan(float pointX, float pointY) const;

    /**
    * @brief It is called if the pointer moves while touching.
    *
    * @param[in] pointX     Screen X-coordinate
    * @param[in] pointY     Screen Y-coordinate
    */
    void OnTouchesMoved(float pointX, float pointY) const;

    /**
    * @brief When the touch is finished, it is called.
    *
    * @param[in] pointX     Screen X-coordinate
    * @param[in] pointY     Screen Y-coordinate
    */
    void OnTouchesEnded(float pointX, float pointY) const;

    /**
    * @brief Convert X coordinate to View coordinate.
    *
    * @param[in] deviceX    Device X-coordinate
    */
    float TransformViewX(float deviceX) const;

    /**
    * @brief Convert Y coordinate to View coordinate.
    *
    * @param[in] deviceY    Device Y-coordinate
    */
    float TransformViewY(float deviceY) const;

    /**
    * @brief Convert X coordinate to Screen coordinate.
    *
    * @param[in] deviceX    Device X-coordinate
    */
    float TransformScreenX(float deviceX) const;

    /**
    * @brief Convert Y coordinate to Screen coordinate.
    *
    * @param[in] deviceY    Device Y-coordinate
    */
    float TransformScreenY(float deviceY) const;

private:
    TouchManager* _touchManager;            /**< Touch Manager */
    Csm::CubismMatrix44* _deviceToScreen;   /**< Device to screen matrix */
    Csm::CubismViewMatrix* _viewMatrix;     /**< viewMatrix */
};

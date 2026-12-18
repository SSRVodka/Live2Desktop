/**
 * @file textureManager.h
 * @brief A source file defining the texture manager of the application.
 *
 * @author SSRVodka
 * @date   Feb 12, 2024
 */

#pragma once

#include <string>
#include <vector>
#include <AppOpenGLWrapper.hpp>

class TextureManager {
  public:
    TextureManager() = default;
    TextureManager(const TextureManager&) = delete;
    TextureManager& operator=(const TextureManager&) = delete;
    ~TextureManager();
    GLuint CreateTextureFromPngFile(const std::string& fileName);

  private:
    std::vector<GLuint> textures;
};

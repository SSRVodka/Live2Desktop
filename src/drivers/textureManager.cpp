#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include "drivers/textureManager.h"
#include "drivers/tools.h"

TextureManager::~TextureManager() {
    if (!textures.empty()) APP_CALL_GLFUNC glDeleteTextures(textures.size(), textures.data());
}

GLuint TextureManager::CreateTextureFromPngFile(const std::string& fileName) {
    unsigned int size;
    auto* bytes = ToolFunctions::LoadFileAsBytes(fileName, &size);
    if (!bytes) return 0;
    int width, height;
    auto* png = stbi_load_from_memory(bytes, size, &width, &height, nullptr, STBI_rgb_alpha);
    ToolFunctions::ReleaseBytes(bytes);
    if (!png) return 0;
#ifdef PREMULTIPLIED_ALPHA_ENABLE
    for (size_t i = 0; i < size_t(width) * height; ++i) {
        auto* pixel = png + 4 * i;
        for (int c = 0; c < 3; ++c)
            pixel[c] = pixel[c] * (pixel[3] + 1) >> 8;
    }
#endif
    GLuint textureId = 0;
    APP_CALL_GLFUNC glGenTextures(1, &textureId);
    APP_CALL_GLFUNC glBindTexture(GL_TEXTURE_2D, textureId);
    APP_CALL_GLFUNC glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, png);
    APP_CALL_GLFUNC glGenerateMipmap(GL_TEXTURE_2D);
    APP_CALL_GLFUNC glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    APP_CALL_GLFUNC glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    APP_CALL_GLFUNC glBindTexture(GL_TEXTURE_2D, 0);

    stbi_image_free(png);
    textures.push_back(textureId);
    return textureId;
}

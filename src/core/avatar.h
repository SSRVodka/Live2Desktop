#pragma once
#include <string>
#include <functional>
#include <optional>

struct AvatarCapabilities {
    bool expressions = false;
    bool tapMotions = false;
};

// Called on the host's rendering thread, with a current graphics context.
class AvatarEngine {
public:
    virtual ~AvatarEngine() = default;
    // Run commit after preparing a valid replacement and before swapping it in.
    using Commit = std::function<bool()>;
    virtual bool load(const std::string& name, const Commit& commit = {}) = 0;
    virtual AvatarCapabilities capabilities() const = 0;
    virtual void resize(int pixelWidth, int pixelHeight) = 0;
    // A silent playback frame has value zero. No value leaves the engine free to use motion audio.
    virtual void draw(float seconds, std::optional<float> speechRms) = 0;
    virtual void look(float x, float y) = 0;
    virtual bool expression(const std::string&) { return false; }
    virtual void tap() = 0;
};

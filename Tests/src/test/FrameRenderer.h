// FrameRenderer.h

#ifndef FRAME_RENDERER_H
#define FRAME_RENDERER_H

#include <string>
#include <vector>

namespace test
{
class FrameRenderer
{
public:
    void render(const std::vector<std::string>& nextFrame);

    void reset();

private:
    std::vector<std::string> previousFrame;
};
}

#endif // FRAME_RENDERER_H

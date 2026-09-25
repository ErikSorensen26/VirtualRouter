// FrameRenderer.cpp

#include "FrameRenderer.h"

#include <iostream>

namespace test
{
void FrameRenderer::render(const std::vector<std::string>& nextFrame)
{
    const size_t commonLines = std::min(previousFrame.size(), nextFrame.size());
    
    std::cout << "\033[H";

    for (size_t i = 0; i < nextFrame.size(); ++i)
    {
        if (i >= commonLines || previousFrame[i] != nextFrame[i])
        {
            std::cout << "\033[" << (i + 1) << ";1H";
            std::cout << "\033[K";
            std::cout << nextFrame[i];
        }
    }

    if (previousFrame.size() > nextFrame.size())
    {
        for (size_t i = nextFrame.size(); i < previousFrame.size(); ++i)
        {
            std::cout << "\033[" << (i + 1) << ";1H";
            std::cout << "\033[K";
        }
    }

    std::cout << std::flush;

    previousFrame = nextFrame;
}

void FrameRenderer::reset()
{
    previousFrame.clear();
}
}

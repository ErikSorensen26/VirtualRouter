// Manager.cpp

#include "Manager.hpp"
#include "Compiler.hpp"

namespace command
{
Manager::Manager(const std::string& grammarDir, const std::string& showDir,
                 const std::string& binaryPath)
    : image(load({grammarDir, showDir}, binaryPath)),
      commandTree(image),
      showFormats(image)
{
}
}

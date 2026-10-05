// Manager.hpp: owns the compiled command binary and the readers over it.

#ifndef COMMAND_MANAGER_HPP
#define COMMAND_MANAGER_HPP

#include <string>

#include "Image.hpp"
#include "command/tree/CommandTree.h"
#include "command/show/Formats.hpp"

namespace command
{
/// @brief Loads the binary (compiling it when stale) and hands out its tree and show formats; neither copied nor moved, since both readers borrow its image.
class Manager
{
public:
    Manager(const std::string& grammarDir, const std::string& showDir, const std::string& binaryPath);

    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;
    Manager(Manager&&) = delete;
    Manager& operator=(Manager&&) = delete;

    /// @brief The grammar; mutable because port counts are patched in after loading.
    cli::tree::CommandTree& tree() { return commandTree; }
    const cli::tree::CommandTree& tree() const { return commandTree; }

    /// @brief The show formats.
    const show::Formats& formats() const { return showFormats; }

private:
    Image image;                         ///< Declared first: both readers borrow it.
    cli::tree::CommandTree commandTree;
    show::Formats showFormats;
};
}

#endif // COMMAND_MANAGER_HPP

/**
 * @file Manager.h
 * @brief Owns the compiled command binary and the readers over it.
 * @ingroup COMMAND
 */

/**
 * @defgroup COMMAND Command Binary
 * @brief Compiles the grammar and show formats into one packed binary and reads it back.
 */

#ifndef COMMAND_MANAGER_HPP
#define COMMAND_MANAGER_HPP

#include <string>

#include "Image.h"
#include "command/tree/CommandTree.h"
#include "command/show/Formats.h"

namespace command
{
/**
 * @brief Loads the command binary once and owns the readers that borrow from it.
 * @ingroup COMMAND
 *
 * Construction loads the binary, compiling it first when it is missing or out of date (see load()), and then builds
 * the two readers over the loaded Image: the CLI grammar (CommandTree) and the show formats (show::Formats). The
 * program creates one Manager at startup and hands out pointers to its tree and formats, so it must outlive
 * everything that holds them.
 *
 * Both readers keep a pointer to the Image, which is a member of this object. Copying or moving the Manager would
 * leave them pointing at the old one, so neither is allowed.
 */
class Manager
{
public:
    /**
     * @brief Loads the binary and builds the grammar and show-format readers over it.
     *
     * @param grammarDir Directory of grammar `.json` files the binary is compiled from.
     * @param showDir    Directory of show format `.xml` files the binary is compiled from.
     * @param binaryPath The compiled binary to open; rewritten when it is missing or older than the sources.
     *
     * @throws std::runtime_error When the binary has to be rebuilt and a source is invalid or the file cannot be
     *         written, or when it cannot be opened even after a rebuild.
     */
    Manager(const std::string& grammarDir, const std::string& showDir, const std::string& binaryPath);

    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;
    Manager(Manager&&) = delete;
    Manager& operator=(Manager&&) = delete;

    /**
     * @brief The CLI grammar.
     *
     * Not const because the grammar is adjusted after loading: CliEngine applies the hardware's port counts to the
     * tree's interface-number placeholders, which changes how the tree reads but not the binary.
     *
     * @return The tree, valid for the life of the Manager.
     */
    cli::tree::CommandTree& tree() { return commandTree; }

    /**
     * @brief The CLI grammar, read-only.
     *
     * @return The tree, valid for the life of the Manager.
     */
    const cli::tree::CommandTree& tree() const { return commandTree; }

    /**
     * @brief The show formats.
     *
     * @return The formats, valid for the life of the Manager.
     */
    const show::Formats& formats() const { return showFormats; }

private:
    Image image;                       ///< The loaded binary. Declared first so it is built before, and destroyed after, the readers that borrow from it.
    cli::tree::CommandTree commandTree; ///< Reads the grammar sections of @c image.
    show::Formats showFormats;         ///< Reads the show format sections of @c image.
};
}

#endif // COMMAND_MANAGER_HPP

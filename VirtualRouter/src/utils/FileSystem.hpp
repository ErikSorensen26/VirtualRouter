/**
 * @file FileSystem.hpp
 * @brief Filesystem abstraction used for all router persistence.
 * @ingroup UTILS
 */

#ifndef FILE_SYSTEM_HPP
#define FILE_SYSTEM_HPP

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "utils/Mock.hpp"

namespace utils
{
/**
 * @brief Concrete filesystem implementation used by the router process.
 *
 * Backed by POSIX operations including `open`, `mmap`, and `std::ofstream`. `readFile` maps the file and copies it
 * into the caller's string. Not thread-safe; callers serialize access.
 */
class FileSystem
{
public:
    MOCK ~FileSystem() = default;

    /// @brief Reads the whole file into @p content; false when it cannot be opened or mapped (an empty file cannot be mapped).
    MOCK bool readFile(const std::string& path, std::string& content)
    {
        int fd = open(path.c_str(), O_RDONLY);
        if (fd < 0) return false;

        struct stat st;
        if (fstat(fd, &st) != 0) { close(fd); return false; }

        void* data = mmap(nullptr, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (data == MAP_FAILED) { close(fd); return false; }

        content.assign((char*)data, st.st_size);
        munmap(data, st.st_size);
        close(fd);
        return true;
    }

    /// @brief Replaces the file with @p content, creating it if needed; false when it cannot be opened for writing.
    MOCK bool writeFile(const std::string& path, const std::string& content)
    {
        std::ofstream file(path, std::ios::out | std::ios::trunc);
        if (!file.is_open())
        {
            return false; // Cannot open the file for writing
        }

        file << content;
        file.close();
        return true;
    }

    /// @brief Whether @p path exists, of any file type.
    MOCK bool fileExists(const std::string& path)
    {
        return std::filesystem::exists(path);
    }

    /// @brief Deletes @p path; a missing file or a failed delete is ignored.
    MOCK void removeFile(const std::string& path)
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};
} // namespace utils

#endif // FILE_SYSTEM_HPP

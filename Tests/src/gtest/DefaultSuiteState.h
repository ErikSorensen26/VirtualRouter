// DefaultSuiteState.h

#ifndef DEFAULT_SUITE_STATE_H
#define DEFAULT_SUITE_STATE_H

#include <string>

namespace test::gtest
{
class DefaultSuiteState
{
public:
    explicit DefaultSuiteState(const std::string& path);

    bool load(std::string& filter) const;

    void save(const std::string& filter) const;

private:
    std::string path;
};
}

#endif // DEFAULT_SUITE_STATE_H

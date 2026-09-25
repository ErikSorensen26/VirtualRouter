// GtestModeState.h

#ifndef GTEST_MODE_STATE_H
#define GTEST_MODE_STATE_H

#include <set>
#include <string>

namespace test::gtest
{
class GtestModeState
{
public:
    explicit GtestModeState(const std::string& path);

    void save(const std::string& scope, const std::set<std::string>& disabledTests) const;

    bool load(std::string& scope, std::set<std::string>& disabledTests) const;

    void clear() const;

private:
    std::string path;
};
}

#endif // GTEST_MODE_STATE_H

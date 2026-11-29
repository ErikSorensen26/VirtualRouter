// CmdCondition.cpp

#include "CmdCondition.h"

#include <stdexcept>
#include <string>

#include "utils/TokenHash.hpp"

namespace show::cmdcond
{
class Condition::Parser
{
public:
    Parser(std::string_view src, Condition& out) : src(src), c(out) {}

    void run()
    {
        c.root = orExpr();
        skipSpace();
        if (pos != src.size()) error("unexpected '" + std::string(1, src[pos]) + "'");
    }

private:
    int add(Kind kind, int a = -1, int b = -1)
    {
        Node n;
        n.kind = kind;
        n.a = a;
        n.b = b;
        c.nodes.push_back(n);
        return static_cast<int>(c.nodes.size()) - 1;
    }

    int orExpr()
    {
        int v = andExpr();
        while (accept("||")) v = add(Kind::OR, v, andExpr());
        return v;
    }

    int andExpr()
    {
        int v = notExpr();
        while (accept("&&")) v = add(Kind::AND, v, notExpr());
        return v;
    }

    int notExpr()
    {
        if (accept("!")) return add(Kind::NOT, notExpr());
        return atom();
    }

    int atom()
    {
        skipSpace();
        if (accept("("))
        {
            const int v = orExpr();
            if (!accept(")")) error("missing ')'");
            return v;
        }
        return path();
    }

    int path()
    {
        const int first = static_cast<int>(c.hashes.size());
        bool start = false, end = false, any = false;

        while (true)
        {
            skipSpace();
            if (pos >= src.size()) break;
            const char ch = src[pos];
            if (ch == '^')
            {
                if (any) error("'^' must start a path");
                start = true;
                any = true;
                ++pos;
                continue;
            }
            if (ch == '$')
            {
                end = true;
                any = true;
                ++pos;
                skipSpace();
                if (pos < src.size() && isWordChar(src[pos])) error("'$' must end a path");
                break;
            }
            if (!isWordChar(ch)) break;

            const size_t from = pos;
            while (pos < src.size() && isWordChar(src[pos])) ++pos;
            c.hashes.push_back(utils::tokenHash(src.substr(from, pos - from)));
            any = true;
        }

        if (!any) error("expected a command word");
        const int n = add(Kind::PATH, first, static_cast<int>(c.hashes.size()) - first);
        c.nodes[static_cast<size_t>(n)].start = start;
        c.nodes[static_cast<size_t>(n)].end = end;
        return n;
    }

    static bool isWordChar(char ch)
    {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
            || ch == '_' || ch == '-' || ch == '.' || ch == ':';
    }

    bool accept(std::string_view token)
    {
        skipSpace();
        if (src.substr(pos, token.size()) != token) return false;
        pos += token.size();
        return true;
    }

    void skipSpace()
    {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) ++pos;
    }

    [[noreturn]] void error(const std::string& what) const
    {
        throw std::runtime_error(what + " at position " + std::to_string(pos));
    }

    std::string_view src;
    Condition& c;
    size_t pos = 0;
};

Condition::Condition(std::string_view src)
{
    Parser(src, *this).run();
}

bool Condition::holds(std::span<const uint32_t> words, size_t from) const
{
    return eval(root, words, from);
}

namespace
{
bool subsequence(std::span<const uint32_t> path, size_t pFrom, size_t pTo,
                        std::span<const uint32_t> words, size_t wFrom, size_t wTo)
{
    size_t at = wFrom;
    for (size_t i = pFrom; i < pTo; ++i)
    {
        while (at < wTo && words[at] != path[i]) ++at;
        if (at == wTo) return false;
        ++at;
    }
    return true;
}

bool matches(std::span<const uint32_t> path, bool start, bool end, std::span<const uint32_t> words, size_t from)
{
    const size_t size = words.size();
    const size_t n = size > from ? size - from : 0;

    if (path.empty()) return start && end ? n == 0 : true;

    size_t at = from;
    size_t first = 0;
    if (start)
    {
        if (n == 0 || words[from] != path[0]) return false;
        at = from + 1;
        first = 1;
    }

    if (end)
    {
        if (first == path.size()) return at == size;
        if (size <= at || words[size - 1] != path.back()) return false;
        return subsequence(path, first, path.size() - 1, words, at, size - 1);
    }
    return subsequence(path, first, path.size(), words, at, size);
}
}

bool Condition::eval(int at, std::span<const uint32_t> words, size_t from) const
{
    const Node& n = nodes[static_cast<size_t>(at)];
    switch (n.kind)
    {
        case Kind::OR:  return eval(n.a, words, from) || eval(n.b, words, from);
        case Kind::AND: return eval(n.a, words, from) && eval(n.b, words, from);
        case Kind::NOT: return !eval(n.a, words, from);
        case Kind::PATH: break;
    }
    return matches(std::span<const uint32_t>(hashes).subspan(static_cast<size_t>(n.a), static_cast<size_t>(n.b)),
                   n.start, n.end, words, from);
}

void validate(std::string_view src)
{
    const Condition parsed(src);
    (void)parsed;
}

bool holds(std::string_view src, std::span<const uint32_t> words, size_t from)
{
    return Condition(src).holds(words, from);
}
}

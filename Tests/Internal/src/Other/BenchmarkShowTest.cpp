// BenchmarkShowTest.cpp: how the show interpreter scales with the rows it renders.

#include <gtest/gtest.h>
#include <command/Compiler.h>
#include <command/show/Formats.h>
#include <registry/show/data/Binding.hpp>
#include <registry/show/interpret/Interpreter.h>
#include <registry/show/format/Legend.h>
#include <registry/show/format/LineBuilder.h>
#include <registry/show/format/Output.h>
#include <registry/show/format/Table.h>
#include <utils/TokenHash.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <unistd.h>

namespace
{
// A table of N rows whose cells are list props nested under the rows list, as a generated prop tree lays them out.
struct RowsTree
{
    struct Root { size_t rows; };

    template <typename F>
    static bool visitProp(uint32_t tok, Root& root, F&& visit)
    {
        auto list = [&](const char* prefix)
        {
            std::vector<std::string> v;
            v.reserve(root.rows);
            for (size_t i = 0; i < root.rows; ++i) v.push_back(prefix + std::to_string(i));
            visit(std::move(v));
            return true;
        };
        if (tok == "rows"_tok) return list("row");
        if (tok == "name"_tok) return list("name");
        if (tok == "addr"_tok) return list("10.0.");
        return false;
    }

    static void scopeOf(uint32_t tok, std::vector<uint32_t>& out)
    {
        if (tok == "name"_tok || tok == "addr"_tok) out.push_back("rows"_tok);
    }
};

constexpr const char* TABLE = R"(<show>
    <table label="t" gap="2" sep="dash">
        <col label="n" title="Name"/>
        <col label="a" title="Address"/>
        <rows in="${rows}">
            <cell>${name}</cell>
            <cell>${addr}</cell>
        </rows>
    </table>
</show>)";

class TempDir
{
public:
    TempDir()
    {
        static std::atomic<unsigned> counter{0};
        root = std::filesystem::temp_directory_path() / ("showbench-" + std::to_string(::getpid()) + "-" + std::to_string(counter++));
        std::filesystem::create_directories(root / "grammar");
        std::filesystem::create_directories(root / "show");
        std::ofstream(root / "grammar" / "Mode0.json") << R"({ "prompt": "#", "commands": [ { "name": "exit", "description": "" } ] })";
    }
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(root, ec); }
    void format(const std::string& name, const std::string& xml) const
    {
        const std::string tagged = std::regex_replace(xml, std::regex("<show\\s*(/?)>"),
            "<show name=\"" + name + "\"$1>", std::regex_constants::format_first_only);
        std::ofstream(root / "show" / (name + ".xml")) << tagged;
    }
    command::Image compile() const
    {
        return command::Image(command::Storage(command::compile({ (root / "grammar").string(), (root / "show").string() })));
    }
private:
    std::filesystem::path root;
};

double renderMs(const show::Formats& formats, size_t rows, size_t* outBytes)
{
    RowsTree::Root root{ rows };
    show::ShowContext values = show::contextOfTree<RowsTree>(root);
    show::formatter::Builder out;

    const auto start = std::chrono::steady_clock::now();
    show::Interpreter(out, values).render(show::Node(formats, *formats.find("bench")));
    const std::string text = out.finish().str();
    const auto stop = std::chrono::steady_clock::now();

    if (outBytes) *outBytes = text.size();
    return std::chrono::duration<double, std::milli>(stop - start).count();
}
}

class ShowBenchmarkTest : public ::testing::Test {};

TEST_F(ShowBenchmarkTest, TableRenderScalesWithRows)
{
    TempDir dir;
    dir.format("bench", TABLE);
    command::Image image = dir.compile();
    show::Formats formats(image);

    std::vector<size_t> sizes{ 500u, 1000u, 2000u, 4000u };
    if (const char* only = std::getenv("SHOW_BENCH_ROWS")) sizes = { static_cast<size_t>(std::atoi(only)) };

    double previous = 0;
    for (size_t rows : sizes)
    {
        size_t bytes = 0;
        const double ms = renderMs(formats, rows, &bytes);
        std::printf("show table  %5zu rows  %9.2f ms  %7.3f us/row  %zu bytes%s\n", rows, ms, ms * 1000 / static_cast<double>(rows), bytes,
            previous > 0 ? ("  x" + std::to_string(ms / previous).substr(0, 4) + " vs half").c_str() : "");
        previous = ms;
        EXPECT_GT(bytes, rows * 8);
    }
}

TEST_F(ShowBenchmarkTest, CompileCostOfTheFormat)
{
    TempDir dir;
    dir.format("bench", TABLE);
    const auto start = std::chrono::steady_clock::now();
    command::Image image = dir.compile();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("show compile  1 format  %.2f ms\n", ms);
    EXPECT_NE(show::Formats(image).find("bench"), nullptr);
}

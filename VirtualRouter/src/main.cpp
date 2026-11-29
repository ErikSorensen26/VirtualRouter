// Problem where enqueue is dequeueing and then eventually it stopes anqueueing and then the queue gets fu

#include <Logger.h>
#include <Global.h>
#include <getopt.h>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <vector>
#include <CrashHandler.hpp>
#include <RCU.hpp>
#include <arpa/inet.h>

#include "cli/session/CliEngine.h"
#include "command/Manager.h"
#include "cli/session/CliSession.h"

#ifdef VR_ENABLE_WEB
#include "web/WebSessionManager.hpp"
#endif

#include <VirtualRouter.h>

#include "http/HttpServer.h"
#include "http/rest/RestApi.h"

struct StartupArgs
{
    std::string unixPath;
    int tcpPort = -1;
    bool debug = false;
    bool noDefault = false;
    bool startupFile = false;
    bool routerConfigFile = false;
    bool hwConfigFile = false;
    int restPort = -1;
    std::string restBind = "127.0.0.1";
    std::string restVrf = DEFAULT_VRF;
    std::string restToken;
    core::StartupFiles fs;
};

enum RestOption : int
{
    REST_PORT = 256,
    REST_BIND,
    REST_VRF,
    REST_TOKEN
};

void printHelp(const char* prog)
{
    std::cout << "Usage: " << prog << " [options]\n\n"
              << "Options:\n"
              << "    -h, --help                Show this help message and exit\n"
              << "    -u, --unix [PATH]         Enable UNIX socket API, bind to [PATH]\n"
              << "    -t, --tcp [PORT]          Enable TCP socket API, listen on [PORT]\n"
              << "    -D, --no-default          Disable startup session (no auto CLI session)\n"
              << "    -c, --config <FILE>       Active writable config file (running config)\n"
              << "    -s, --startup-config <F>  Read-only startup config file (bootstrap only)\n"
              << "    -H, --hw-config <FILE>    Hardware config file (interfaces, bindings)\n"
              <<"     -d, --debug               Enabled debug mode (crash logging)\n"
              << "    --rest-port <PORT>        Serve the REST API on <PORT> instead of a CLI session (needs --rest-token)\n"
              << "    --rest-bind <ADDR>        IPv4 address the REST API listens on (default 127.0.0.1)\n"
              << "    --rest-vrf <NAME>         VRF whose TCP stack serves the REST API (default: the default VRF)\n"
              << "    --rest-token <TOKEN>      Bearer token every REST request must present\n"
              << std::endl;
}

bool handleArgs(int& argc, char* argv[], StartupArgs& opts)
{
    const char* shortOpts = "hu:t:Ddc:s:H:";
    const option longOpts[] = {
        {"help",          no_argument,       nullptr, 'h'},
        {"unix",          required_argument, nullptr, 'u'},
        {"tcp",           required_argument, nullptr, 't'},
        {"no-default",    no_argument,       nullptr, 'D'},
        {"config",        required_argument, nullptr, 'c'},
        {"startup-config",required_argument, nullptr, 's'},
        {"hw-config",     required_argument, nullptr, 'H'},
        {"debug",         no_argument,       nullptr, 'd'},
        {"rest-port",     required_argument, nullptr, REST_PORT},
        {"rest-bind",     required_argument, nullptr, REST_BIND},
        {"rest-vrf",      required_argument, nullptr, REST_VRF},
        {"rest-token",    required_argument, nullptr, REST_TOKEN},
        {nullptr, 0, nullptr, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, shortOpts, longOpts, nullptr)) != -1)
    {
        switch (opt)
        {
            case 'h':
                printHelp(argv[0]);
                return 0;
            case 'u':
                opts.unixPath = optarg;
                break;
            case 't':
                opts.tcpPort = std::stoi(optarg);
                break;
            case 'D':
                opts.noDefault = true;
                break;
            case 'c':
                opts.fs.routerConfigFile = optarg;
                opts.routerConfigFile = true;
                break;
            case 's':
                opts.fs.startupFile = optarg;
                opts.startupFile = true;
                break;
            case 'H':
                opts.fs.hwConfigFile = optarg;
                opts.hwConfigFile = true;
                break;
            case 'd':
                opts.debug = true;
                break;
            case REST_PORT:
                opts.restPort = std::stoi(optarg);
                break;
            case REST_BIND:
                opts.restBind = optarg;
                break;
            case REST_VRF:
                opts.restVrf = optarg;
                break;
            case REST_TOKEN:
                opts.restToken = optarg;
                break;
            default:
                printHelp(argv[0]);
                return 1;
        }
    }

    std::cout << "Starting router with:\n";
    if (opts.unixPath.empty()) std::cout << "UNIX socket: " << opts.unixPath << "\n";
    //if (tcpPort != -1) std::cout << "Listening on TCP port: " << tcpPort << "\n";
    if (opts.tcpPort != -1) { std::cout << "Unsupported" << std::endl; exit(0); }
    if (!opts.routerConfigFile) std::cout << "Config file: " << opts.fs.routerConfigFile << "\n";
    if (!opts.startupFile) std::cout << "Startup config file: " << opts.fs.startupFile << "\n";
    if (!opts.hwConfigFile) std::cout << "Hardware config file: " << opts.fs.hwConfigFile << "\n";

    return true;
}

static int runRest(core::Global& global, const StartupArgs& opts)
{
    if (opts.restToken.empty())
    {
        std::cerr << "--rest-port needs --rest-token: refusing to serve an unauthenticated API.\n";
        return 1;
    }
    if (opts.restPort < 1 || opts.restPort > 65535)
    {
        std::cerr << "--rest-port must be between 1 and 65535.\n";
        return 1;
    }

    in_addr bind{};
    if (inet_pton(AF_INET, opts.restBind.c_str(), &bind) != 1)
    {
        std::cerr << "--rest-bind must be an IPv4 address.\n";
        return 1;
    }

    core::VirtualRouter* vrf = global.getRoutingInstance(opts.restVrf);
    if (!vrf)
    {
        std::cerr << "No VRF named '" << opts.restVrf << "' to serve the REST API.\n";
        return 1;
    }

    utils::RCU::registerThread();

    rest::Api api(global, opts.restToken);
    http::Server server(vrf->getTcp(), [&api](const http::Request& request) { return api.handle(request); });

    types::IPAddress address;
    address.setV4(ntohl(bind.s_addr));
    if (!server.listen(transport::tcp::TcpEndpoint{address, static_cast<transport::tcp::TcpPort>(opts.restPort)}))
    {
        std::cerr << "Cannot listen on " << opts.restBind << ":" << opts.restPort << ".\n";
        return 1;
    }

    std::cout << "REST API listening on " << opts.restBind << ":" << opts.restPort << std::endl;
    while (true)
    {
        vrf->getTcp().pump(10);
        server.sweep();
    }
    return 0;
}

int main(int argc, char* argv[])
{
    StartupArgs opts;
    if (!handleArgs(argc, argv, opts)) return 0;

    if (opts.debug) {
        utils::setupCrashLogging();
    }

    utils::Logger::getInstance().initialize(true, /*isolateMode*/false);

    utils::FileSystem fs;
    core::GlobalProperties props(fs);
    props.enableRouting = true;
    props.stfs = opts.fs;
    command::Manager* commands = new command::Manager(COMMAND_TREE, SHOW_FORMATS, COMMAND_BIN);
    props.tree = &commands->tree();
    props.formats = &commands->formats();

    core::Global* global = new core::Global(props);

    global->loadStartupConfig();

    cli::CliEngine* engine = global->engine;

    if (opts.restPort != -1)
    {
        return runRest(*global, opts);
    }
    else if (!opts.unixPath.empty())
    {
#ifdef VR_ENABLE_WEB
        web::WebSessionManager* webMgr = new web::WebSessionManager(*global, opts.unixPath);
        webMgr->loop(10);
#else
        std::cerr << "This build has no web support: rebuild with -DVR_ENABLE_WEB=ON to use --unix-path.\n";
        return 1;
#endif
    }
    else if (!opts.noDefault)
    {
        utils::RCU::registerThread();
        auto session = engine->createSession(false);
        session->handlePrompt();
        while (true)
        {
            session->handleInput();
        }
        utils::RCU::unregisterThread();
    }
    else
    {
        while (true) {}
    }
    return 0;
}

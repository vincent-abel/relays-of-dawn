#include "server/server.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "core/paths.h"
#include "net/tls.h"

namespace {

volatile std::sig_atomic_t gRunning = 1;

void onSignal(int) { gRunning = 0; }

void printUsage(const char* argv0) {
    std::printf("Usage: %s [--host ADDR] [--port PORT] [--seed N] [--db PATH] [--server-name NAME] [--no-lan-discovery] [--key PATH]\n"
                "       %s [--db PATH] --reset-password LOGIN\n"
                "  --key PATH              file of the key by which the players know the server (default: the database's name and .key).\n"
                "                          Keep a copy of it with the database: with another key, every player is warned.\n"
                "  --reset-password LOGIN  give the account another password, show it, and stop. The player signs in again with it.\n",
                argv0, argv0);
}

// For a player who has forgotten his password: another one, drawn at random, that he can change.
int resetPassword(const wx::server::ServerConfig& cfg, const std::string& typed) {
    std::error_code ec;
    if (!std::filesystem::exists(wx::fsPath(cfg.dbPath), ec)) {
        std::fprintf(stderr, "No database at %s\n", cfg.dbPath.c_str());
        return 1;
    }
    wx::server::WorldStore store;
    std::string error;
    if (!store.open(cfg.dbPath, cfg.seed, error)) {
        std::fprintf(stderr, "Cannot open %s: %s\n", cfg.dbPath.c_str(), error.c_str());
        return 1;
    }
    const std::string login = wx::net::accountLogin(typed);
    const auto account = store.findAccount(login);
    if (!account) {
        std::fprintf(stderr, "No account of that login\n");
        return 1;
    }
    const std::string password = wx::net::randomHex(8);
    if (password.empty() || !store.setPassword(account->playerId, wx::net::hashPassword(password)) || !store.forgetOtherTokens(account->playerId, {})) {
        std::fprintf(stderr, "Could not change the password\n");
        return 1;
    }
    std::printf("New password of %s: %s\n", login.c_str(), password.c_str());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    wx::server::ServerConfig cfg;
    std::string resetLogin;

    // The arguments in UTF-8, so that a --db path named with accents survives on Windows.
    const std::vector<std::string> args = wx::utf8Arguments(argc, argv);
    const int count = int(args.size());
    for (int i = 1; i < count; ++i) {
        const std::string& arg = args[i];
        auto nextArg = [&](const char* flag) -> const char* {
            if (i + 1 >= count) {
                std::fprintf(stderr, "Missing value for %s\n", flag);
                return nullptr;
            }
            return args[++i].c_str();
        };
        if (arg == "--host") {
            const char* v = nextArg("--host");
            if (!v) return 1;
            cfg.bindHost = v;
        } else if (arg == "--port") {
            const char* v = nextArg("--port");
            if (!v) return 1;
            cfg.port = uint16_t(std::strtoul(v, nullptr, 10));
        } else if (arg == "--seed") {
            const char* v = nextArg("--seed");
            if (!v) return 1;
            cfg.seed = std::strtoull(v, nullptr, 10);
        } else if (arg == "--db") {
            const char* v = nextArg("--db");
            if (!v) return 1;
            cfg.dbPath = v;
        } else if (arg == "--server-name") {
            const char* v = nextArg("--server-name");
            if (!v) return 1;
            cfg.serverName = v;
        } else if (arg == "--key") {
            const char* v = nextArg("--key");
            if (!v) return 1;
            cfg.keyPath = v;
        } else if (arg == "--reset-password") {
            const char* v = nextArg("--reset-password");
            if (!v) return 1;
            resetLogin = v;
        } else if (arg == "--no-lan-discovery") {
            cfg.lanDiscovery = false;
        } else if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "Unknown option: %s\n", arg.c_str());
            printUsage(argv[0]);
            return 1;
        }
    }

    if (!resetLogin.empty()) return resetPassword(cfg, resetLogin);

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);

    wx::server::GameServer server;
    std::string error;
    if (!server.start(cfg, error)) {
        std::fprintf(stderr, "Failed to start server: %s\n", error.c_str());
        return 1;
    }

    const wx::PlanetKey& hub = server.hubPlanet();
    std::printf("relays-of-dawn-server listening on %s:%u (seed=%llu, db=%s, hub cell=%d,%d,%d planet=%d)\n",
                cfg.bindHost.c_str(), server.localPort(), static_cast<unsigned long long>(cfg.seed), cfg.dbPath.c_str(),
                hub.star.cell.x, hub.star.cell.y, hub.star.cell.z, hub.planet);
    std::printf("key of the server: %s\n", server.keyFingerprint().c_str());
    std::fflush(stdout);

    while (gRunning) server.step(20);

    std::printf("Shutting down relays-of-dawn-server...\n");
    server.stop();
    return 0;
}

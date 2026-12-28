#include "game/server_identity.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <vector>

#include "core/paths.h"
#include "game/savegame.h"
#include "net/protocol.h"

namespace wx {

namespace {

constexpr const char* kHeader = "relays-of-dawn identities 1";
constexpr const char* kPrivateNetwork = "lan";

// a.b.c.d, each within 0..255.
bool parseIpv4(const std::string& host, int (&part)[4]) {
    char after = 0;
    if (std::sscanf(host.c_str(), "%3d.%3d.%3d.%3d%c", &part[0], &part[1], &part[2], &part[3], &after) != 4) return false;
    return std::all_of(std::begin(part), std::end(part), [](int v) { return v >= 0 && v <= 255; });
}

bool onPrivateNetwork(const std::string& host) {
    int p[4];
    if (parseIpv4(host, p)) {
        return p[0] == 127 || p[0] == 10 || (p[0] == 192 && p[1] == 168) || (p[0] == 172 && p[1] >= 16 && p[1] <= 31) || (p[0] == 169 && p[1] == 254);
    }
    if (host.find(':') != std::string::npos) return host == "::1";
    if (!host.empty() && host[0] >= '0' && host[0] <= '9') return false;      // an address written as one number
    return host.find('.') == std::string::npos || host.ends_with(".local");      // a bare name is one of the network's
}

std::string randomToken() {
    std::random_device random;      // the system's own source
    std::string token;
    for (int i = 0; i < 8; ++i) {
        char part[9];
        std::snprintf(part, sizeof(part), "%08x", unsigned(random()));
        token += part;
    }
    return token;
}

}  // namespace

std::string defaultIdentityPath() { return besideSavePath("identities.txt"); }

std::string serverIdentityKey(const std::string& host, uint16_t port) {
    std::string name = host;
    std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; });
    if (onPrivateNetwork(name)) return kPrivateNetwork;
    return name + ":" + std::to_string(port);
}

std::string serverIdentity(const std::string& path, const std::string& host, uint16_t port, std::string& error) {
    namespace fs = std::filesystem;
    if (path.empty()) return {};
    const std::string key = serverIdentityKey(host, port);
    const fs::path file = fsPath(path);
    std::error_code ec;
    std::vector<std::string> lines;
    if (fs::exists(file, ec)) {
        std::ifstream in(file);
        std::string line;
        // A file that cannot be read is left as it is: the accounts it opens would be lost with it.
        if (!in || !std::getline(in, line) || line != kHeader) {
            error = "cannot read " + path;
            return {};
        }
        while (std::getline(in, line)) {
            const size_t space = line.rfind(' ');
            if (space != std::string::npos && line.compare(0, space, key) == 0) {
                const std::string token = line.substr(space + 1);
                if (net::isValidToken(token)) return token;
                continue;
            }
            lines.push_back(line);
        }
    }
    if (ec) {
        error = "cannot read " + path;
        return {};
    }
    const std::string token = randomToken();
    lines.push_back(key + " " + token);
    if (file.has_parent_path()) fs::create_directories(file.parent_path(), ec);
    // Written aside, closed to the other users of the machine before anything is in it, then put in place.
    const fs::path aside = fsPath(path + ".new");
    bool written = false;
    {
        std::ofstream out(aside, std::ios::trunc);
        fs::permissions(aside, fs::perms::owner_read | fs::perms::owner_write, ec);
        if (out && !ec) {
            out << kHeader << "\n";
            for (const std::string& l : lines) out << l << "\n";
            out.flush();
            written = bool(out);
        }
    }
    if (written) fs::rename(aside, file, ec);
    if (!written || ec) {
        std::error_code ignored;
        fs::remove(aside, ignored);
        error = "cannot write " + path;
        return {};
    }
    return token;
}

}  // namespace wx

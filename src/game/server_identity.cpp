#include "game/server_identity.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <sstream>
#include <vector>

#include "core/paths.h"
#include "game/savegame.h"
#include "net/protocol.h"

namespace wx {

namespace {

constexpr const char* kHeader = "relays-of-dawn identities 2";
// Files of that kind knew the servers by their addresses, and no released game wrote them: begun anew.
constexpr const char* kOlderHeader = "relays-of-dawn identities 1";

struct Identities {
    std::map<std::string, std::string> keys;       // by address
    std::map<std::string, std::string> secrets;    // by key

    // A file that cannot be read is left as it is: the pilots it opens would be lost with it.
    bool read(const std::string& path, std::string& error) {
        std::error_code ec;
        if (!std::filesystem::exists(fsPath(path), ec)) {
            if (ec) error = "cannot read " + path;
            return !ec;
        }
        std::vector<uint8_t> bytes;
        if (!readWholeFile(path, bytes, error, 1u << 20)) return false;
        std::istringstream in(std::string(bytes.begin(), bytes.end()));
        std::string line;
        std::getline(in, line);
        if (line == kOlderHeader) return true;
        if (line != kHeader) {
            error = "cannot read " + path;
            return false;
        }
        while (std::getline(in, line)) {
            std::istringstream words(line);
            std::string kind, name, value;
            if (!(words >> kind >> name >> value)) continue;
            if (kind == "server") keys[name] = value;
            else if (kind == "secret" && net::isValidToken(value)) secrets[name] = value;
        }
        return true;
    }

    bool write(const std::string& path, std::string& error) const {
        std::string text = std::string(kHeader) + "\n";
        for (const auto& [address, key] : keys) text += "server " + address + " " + key + "\n";
        for (const auto& [key, secret] : secrets) text += "secret " + key + " " + secret + "\n";
        if (writePrivateFile(path, text)) return true;
        error = "cannot write " + path;
        return false;
    }
};

std::string addressOf(const std::string& host, uint16_t port) {
    std::string name = host;
    std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; });
    return name + ":" + std::to_string(port);
}

std::string randomSecret() {
    std::random_device random;      // the system's own source
    std::string secret;
    for (int i = 0; i < 8; ++i) {
        char part[9];
        std::snprintf(part, sizeof(part), "%08x", unsigned(random()));
        secret += part;
    }
    return secret;
}

}  // namespace

std::string defaultIdentityPath() { return besideSavePath("identities.txt"); }

ServerTrust checkServerKey(const std::string& path, const std::string& host, uint16_t port, const std::string& key, std::string& error) {
    Identities known;
    if (!known.read(path, error)) return ServerTrust::Unreadable;
    const auto it = known.keys.find(addressOf(host, port));
    if (it != known.keys.end()) return it->second == key ? ServerTrust::Known : ServerTrust::Changed;
    known.keys[addressOf(host, port)] = key;
    return known.write(path, error) ? ServerTrust::Known : ServerTrust::Unreadable;
}

bool trustServerKey(const std::string& path, const std::string& host, uint16_t port, const std::string& key, std::string& error) {
    Identities known;
    if (!known.read(path, error)) return false;
    known.keys[addressOf(host, port)] = key;
    return known.write(path, error);
}

std::string serverSecret(const std::string& path, const std::string& key, std::string& error) {
    Identities known;
    if (!known.read(path, error)) return {};
    if (const auto it = known.secrets.find(key); it != known.secrets.end()) return it->second;
    const std::string secret = randomSecret();
    known.secrets[key] = secret;
    return known.write(path, error) ? secret : std::string();
}

}  // namespace wx

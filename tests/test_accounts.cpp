// Accounts and the encrypted connection: the keys and passwords, what the game keeps of the servers,
// and a server with its pilots on several machines, over real sockets on this one.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/paths.h"
#include "game/server_identity.h"
#include "net/client.h"
#include "net/tls.h"
#include "server/server.h"
#include "test_dirs.h"

using namespace wx;
using namespace wx::net;

namespace {

int failures = 0;
#define CHECK(expr)                                                       \
    do {                                                                  \
        if (!(expr)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);   \
            ++failures;                                                   \
        }                                                                 \
    } while (0)

const std::string kHome(64, 'a'), kLaptop(64, 'b'), kStranger(64, 'c');

bool contains(const std::vector<uint8_t>& bytes, const std::string& text) {
    return std::search(bytes.begin(), bytes.end(), text.begin(), text.end()) != bytes.end();
}

void testPasswords() {
    const std::string kept = hashPassword("correct horse");
    CHECK(!kept.empty() && kept.find("horse") == std::string::npos && kept != hashPassword("correct horse"));
    CHECK(checkPassword("correct horse", kept) && !checkPassword("correct hors", kept) && !checkPassword("", kept));
    CHECK(!checkPassword("x", "") && !checkPassword("x", "scrypt 1 2 3") && !checkPassword("x", "scrypt 32768 8 1 zz zz"));
    CHECK(accountLogin("Ada_L-1") == "ada_l-1");
    for (const char* bad : {"", "ab", "with space", "abcdefghijklmnopqrstuvwxy", "\xC3\xA9loise"}) CHECK(accountLogin(bad).empty());
    CHECK(!passwordProblem("short", "ada").empty() && !passwordProblem("Ada_L-10", "ada_l-10").empty() && !passwordProblem(std::string(129, 'x'), "ada").empty());
    CHECK(passwordProblem("long enough", "ada").empty());
}

void testMessages() {
    const AccountSignMsg in{7, SignOp::ChangePassword, "ada", "old password", "new password", true};
    AccountSignMsg out;
    std::vector<uint8_t> bytes = encodeAccountSign(in);
    CHECK(decodeAccountSign(bytes.data(), bytes.size(), out));
    CHECK(out.requestId == 7 && out.op == in.op && out.login == in.login && out.password == in.password && out.newPassword == in.newPassword && out.leavePilot);
    CHECK(!decodeAccountSign(bytes.data(), bytes.size() - 1, out));
    bytes[4] = 9;
    CHECK(!decodeAccountSign(bytes.data(), bytes.size(), out));
}

void testEncryption() {
    std::string error;
    const auto identity = TlsIdentity::load("", error);
    CHECK(identity && identity->fingerprint().size() == 64);
    if (!identity) return;
    auto game = TlsSession::client();
    auto server = TlsSession::server(*identity);
    std::vector<uint8_t> toServer, toGame, atServer, atGame, seen;
    auto exchange = [&] {
        for (int i = 0; i < 6; ++i) {
            game->takeOutgoing(toServer);
            seen.insert(seen.end(), toServer.begin(), toServer.end());
            if (!server->receive(toServer.data(), toServer.size(), atServer)) return false;
            toServer.clear();
            server->takeOutgoing(toGame);
            // A byte at a time: the network cuts where it likes.
            for (const uint8_t& byte : toGame)
                if (!game->receive(&byte, 1, atGame)) return false;
            toGame.clear();
        }
        return true;
    };
    CHECK(!game->send(reinterpret_cast<const uint8_t*>("early"), 5));      // nothing goes before the keys are agreed on
    CHECK(exchange() && game->ready() && server->ready());
    CHECK(game->peerFingerprint() == identity->fingerprint());
    const std::string secret = "a password nobody else reads";
    CHECK(game->send(reinterpret_cast<const uint8_t*>(secret.data()), secret.size()) && exchange());
    CHECK(contains(atServer, secret) && !contains(seen, secret));
    // A byte changed on the way ends the connection.
    CHECK(game->send(reinterpret_cast<const uint8_t*>(secret.data()), secret.size()));
    game->takeOutgoing(toServer);
    toServer.back() ^= 1;
    CHECK(!server->receive(toServer.data(), toServer.size(), atServer));
    // And so does what is not encrypted at all.
    auto other = TlsSession::server(*identity);
    const std::string plain = "GET / HTTP/1.1\r\n\r\n";
    CHECK(!other->receive(reinterpret_cast<const uint8_t*>(plain.data()), plain.size(), atServer));
}

void testKeyFile(const std::filesystem::path& dir) {
    std::string error;
    const std::string path = utf8Path(dir / "server.key");
    const auto first = TlsIdentity::load(path, error);
    const auto again = TlsIdentity::load(path, error);
    CHECK(first && again && first->fingerprint() == again->fingerprint());
#ifndef _WIN32
    const auto open = std::filesystem::perms::group_all | std::filesystem::perms::others_all;
    CHECK((std::filesystem::status(dir / "server.key").permissions() & open) == std::filesystem::perms::none);
#endif
    const std::string strange = utf8Path(dir / "strange.key");
    std::ofstream(fsPath(strange)) << "not a key\n";
    CHECK(!TlsIdentity::load(strange, error) && !error.empty());
}

void testIdentityFile(const std::filesystem::path& dir) {
    const std::string path = utf8Path(dir / "identities.txt"), keyA(64, '1'), keyB(64, '2');
    std::string error;
    CHECK(checkServerKey(path, "Play.Example.com", 7777, keyA, error) == ServerTrust::Known);
    CHECK(checkServerKey(path, "play.example.com", 7777, keyA, error) == ServerTrust::Known);
    CHECK(checkServerKey(path, "play.example.com", 7777, keyB, error) == ServerTrust::Changed);
    CHECK(checkServerKey(path, "play.example.com", 7778, keyB, error) == ServerTrust::Known);      // another server
    const std::string secret = serverSecret(path, keyA, error);
    CHECK(isValidToken(secret) && serverSecret(path, keyA, error) == secret);
    CHECK(isValidToken(serverSecret(path, keyB, error)) && serverSecret(path, keyB, error) != secret);
    CHECK(trustServerKey(path, "play.example.com", 7777, keyB, error) && checkServerKey(path, "play.example.com", 7777, keyB, error) == ServerTrust::Known);
    CHECK(serverSecret(path, keyA, error) == secret && error.empty());
#ifndef _WIN32
    const auto open = std::filesystem::perms::group_all | std::filesystem::perms::others_all;
    CHECK((std::filesystem::status(dir / "identities.txt").permissions() & open) == std::filesystem::perms::none);
#endif
    // A file that is something else is left alone.
    const std::string strange = utf8Path(dir / "strange.txt");
    std::ofstream(fsPath(strange)) << "not ours\n";
    CHECK(checkServerKey(strange, "localhost", 1, keyA, error) == ServerTrust::Unreadable && !error.empty());
    CHECK(serverSecret(strange, keyA, error).empty());
    std::string kept;
    std::ifstream in(fsPath(strange));
    std::getline(in, kept);
    CHECK(kept == "not ours");
}

// A server, and machines that join it.
struct World {
    server::GameServer server;
    std::string error;

    bool start(const std::string& db) {
        server::ServerConfig config;
        config.bindHost = "127.0.0.1";
        config.port = 0;
        config.dbPath = db;
        config.lanDiscovery = false;
        return server.start(config, error);
    }
    bool until(const std::vector<NetClient*>& clients, const std::function<bool()>& done) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (!done()) {
            if (std::chrono::steady_clock::now() > end) return false;
            server.step(1);
            for (NetClient* c : clients) c->poll(0.001);
        }
        return true;
    }
    bool join(NetClient& c, const std::string& token) {
        return c.connect("127.0.0.1", server.localPort(), "Ada", 0, error, 0, token) && until({&c}, [&] { return c.state() == ConnectionState::Connected; });
    }
    ActionResultMsg ask(NetClient& c, const AccountSignMsg& request) {
        ActionResultMsg answer;
        answer.error = ActionError::InternalError;
        const uint32_t id = c.accountSign(request);
        bool got = false;
        CHECK(id != 0 && until({&c}, [&] {
            for (const ActionResultMsg& r : c.drainActionResults())
                if (r.requestId == id) {
                    answer = r;
                    got = true;
                }
            return got;
        }));
        return answer;
    }
};

void testAccountOnTwoMachines(const std::filesystem::path& dir) {
    World w;
    const std::string db = utf8Path(dir / "world.db");
    CHECK(w.start(db));
    const std::string key = w.server.keyFingerprint();
    NetClient home, laptop;
    std::string shown;
    home.checkServersWith([&](const std::string& k, std::string& token, std::string&) {
        shown = k;
        token = kHome;
        return true;
    });
    CHECK(w.join(home, "") && shown == key && home.login().empty());
    const PlayerId ada = home.localPlayerId();
    CHECK(w.server.store().adjustWallet(ada, 500, 0.0));

    const AccountSignMsg create{0, SignOp::Create, "Ada", "first password", "", false};
    CHECK(w.ask(home, {0, SignOp::SignOut, "", "", "", false}).error == ActionError::PermissionDenied);      // he would be lost
    CHECK(w.ask(home, {0, SignOp::Create, "Ada", "short", "", false}).error == ActionError::InvalidArgument);
    CHECK(w.ask(home, {0, SignOp::Create, "a b c", "first password", "", false}).error == ActionError::InvalidArgument);
    CHECK(w.ask(home, create).error == ActionError::Ok);
    CHECK(w.ask(home, create).error == ActionError::AlreadyExists);

    // Another machine, with a pilot of its own who has done nothing yet.
    CHECK(w.join(laptop, kLaptop) && laptop.localPlayerId() != ada);
    CHECK(w.ask(laptop, create).error == ActionError::AlreadyExists);      // the login is taken
    const ActionResultMsg wrong = w.ask(laptop, {0, SignOp::SignIn, "ada", "not the password", "", false});
    const ActionResultMsg nobody = w.ask(laptop, {0, SignOp::SignIn, "nobody", "not the password", "", false});
    CHECK(wrong.error == ActionError::PermissionDenied && nobody.error == wrong.error && nobody.message == wrong.message);
    CHECK(w.ask(laptop, {0, SignOp::SignIn, "ADA", "first password", "", false}).error == ActionError::Ok);
    CHECK(w.join(laptop, kLaptop) && laptop.localPlayerId() == ada && laptop.login() == "ada");
    CHECK(w.until({&laptop, &home}, [&] { return home.state() != ConnectionState::Connected; }));      // one pilot, one connection

    // Another password: the machine at home has to sign in again, this one has not.
    CHECK(w.ask(laptop, {0, SignOp::ChangePassword, "", "wrong password", "second password", false}).error == ActionError::PermissionDenied);
    CHECK(w.ask(laptop, {0, SignOp::ChangePassword, "", "first password", "second password", false}).error == ActionError::Ok);
    CHECK(w.join(laptop, kLaptop) && laptop.localPlayerId() == ada);
    CHECK(w.join(home, "") && home.localPlayerId() != ada && home.login().empty());

    // The pilot at home has earned something since: he is not lost without a word.
    CHECK(w.server.store().adjustWallet(home.localPlayerId(), 10, 0.0));
    CHECK(w.ask(home, {0, SignOp::SignIn, "ada", "first password", "", false}).error == ActionError::PermissionDenied);
    const ActionResultMsg warned = w.ask(home, {0, SignOp::SignIn, "ada", "second password", "", false});
    CHECK(warned.error == ActionError::PermissionDenied && warned.createdId == kPilotWouldBeLost);
    CHECK(w.ask(home, {0, SignOp::SignIn, "ada", "second password", "", true}).error == ActionError::Ok);
    CHECK(w.join(home, "") && home.localPlayerId() == ada);
    CHECK(w.server.store().getOrCreateWallet(ada).credits == 1500);

    CHECK(w.ask(home, {0, SignOp::SignOut, "", "", "", false}).error == ActionError::Ok);
    CHECK(w.join(home, "") && home.localPlayerId() != ada);

    // A guest keeps nothing, so he cannot sign in; and nothing is kept in clear.
    NetClient guest;
    CHECK(w.join(guest, "") && w.ask(guest, {0, SignOp::SignIn, "ada", "second password", "", false}).error == ActionError::PermissionDenied);
    w.server.stop();
    std::vector<uint8_t> bytes;
    std::string error;
    CHECK(readWholeFile(db, bytes, error) && contains(bytes, "scrypt ") && !contains(bytes, "second password") && !contains(bytes, kLaptop));

    // The same server after a stop: the same key, the same pilots.
    World again;
    CHECK(again.start(db) && again.server.keyFingerprint() == key);
    CHECK(again.join(laptop, kLaptop) && laptop.localPlayerId() == ada && laptop.login() == "ada");
}

void testTooManyTries() {
    World w;
    CHECK(w.start(":memory:"));
    NetClient ada, stranger;
    CHECK(w.join(ada, kHome) && w.ask(ada, {0, SignOp::Create, "ada", "the password", "", false}).error == ActionError::Ok);
    CHECK(w.join(stranger, kStranger));
    for (int i = 0; i < 5; ++i) CHECK(w.ask(stranger, {0, SignOp::SignIn, "ada", "guess number " + std::to_string(i), "", false}).error == ActionError::PermissionDenied);
    // From then on even the right one waits, on another connection as well.
    CHECK(w.ask(stranger, {0, SignOp::SignIn, "ada", "the password", "", false}).error == ActionError::QuotaExceeded);
    CHECK(w.join(stranger, kStranger) && w.ask(stranger, {0, SignOp::SignIn, "ada", "the password", "", false}).error == ActionError::QuotaExceeded);
    // She is still known on her own machine.
    CHECK(w.join(ada, kHome) && ada.login() == "ada");
}

void testManyAtOnce() {
    World w;
    CHECK(w.start(":memory:"));
    NetClient ada;
    CHECK(w.join(ada, kHome) && w.ask(ada, {0, SignOp::Create, "ada", "the password", "", false}).error == ActionError::Ok);
    // Twelve connections that each guess once, together: no more guesses are looked at than one after another.
    std::vector<std::unique_ptr<NetClient>> guessers;
    std::vector<NetClient*> all;
    for (int i = 0; i < 12; ++i) {
        guessers.push_back(std::make_unique<NetClient>());
        all.push_back(guessers.back().get());
        CHECK(w.join(*all.back(), std::string(63, 'd') + "0123456789abcdef"[i]));
    }
    for (NetClient* c : all) CHECK(c->accountSign({0, SignOp::SignIn, "ada", "a guess of mine", "", false}) != 0);
    size_t looked = 0, refused = 0;
    CHECK(w.until(all, [&] {
        for (NetClient* c : all)
            for (const ActionResultMsg& r : c->drainActionResults()) (r.error == ActionError::QuotaExceeded ? refused : looked) += 1;
        return looked + refused == all.size();
    }));
    CHECK(looked == 5 && refused == 7);
}

void testLeavingIsCounted() {
    World w;
    CHECK(w.start(":memory:"));
    // Asks and goes, again and again: the place is told to wait all the same.
    for (int i = 0; i < 20; ++i) {
        NetClient c;
        CHECK(w.join(c, kStranger) && c.accountSign({0, SignOp::SignIn, "pilot-" + std::to_string(i), "whatever it is", "", false}) != 0);
        c.poll(0.0);
        for (int k = 0; k < 3; ++k) w.server.step(0);
        c.disconnect();
        w.server.step(0);
    }
    NetClient c;
    CHECK(w.join(c, kStranger) && w.ask(c, {0, SignOp::SignIn, "ada", "whatever it is", "", false}).error == ActionError::QuotaExceeded);
    CHECK(w.ask(c, {0, SignOp::Create, "ada", "whatever it is", "", false}).error == ActionError::QuotaExceeded);
}

void testResetWhileHePlays(const std::filesystem::path& dir) {
    World w;
    const std::string db = utf8Path(dir / "reset.db");
    CHECK(w.start(db));
    NetClient thief;
    CHECK(w.join(thief, kStranger) && w.ask(thief, {0, SignOp::Create, "ada", "a stolen one", "", false}).error == ActionError::Ok);
    // As --reset-password does it, from another process.
    server::WorldStore other;
    CHECK(other.open(db, kOfficialSeed, w.error));
    const auto account = other.findAccount("ada");
    CHECK(account && other.setPassword(account->playerId, hashPassword("a new one")) && other.forgetOtherTokens(account->playerId, {}));
    other.close();
    CHECK(w.until({&thief}, [&] { return thief.state() == ConnectionState::Disconnected; }));
    bool told = false;
    for (const ActionResultMsg& r : thief.drainActionResults()) told |= r.requestId == 0 && !r.message.empty();
    CHECK(told);
    CHECK(w.join(thief, kStranger) && thief.login().empty());
    CHECK(w.ask(thief, {0, SignOp::SignIn, "ada", "a stolen one", "", false}).error == ActionError::PermissionDenied);
    CHECK(w.ask(thief, {0, SignOp::SignIn, "ada", "a new one", "", false}).error == ActionError::Ok);
}

void testLeavingBeforeTheAnswer() {
    World w;
    CHECK(w.start(":memory:"));
    NetClient ada;
    CHECK(w.join(ada, kHome) && ada.accountSign({0, SignOp::Create, "ada", "the password", "", false}) != 0);
    ada.disconnect();
    for (int i = 0; i < 100; ++i) w.server.step(2);
    CHECK(!w.server.store().findAccount("ada"));
    // The server stops while it works on one.
    CHECK(w.join(ada, kHome) && ada.accountSign({0, SignOp::Create, "ada", "the password", "", false}) != 0);
    for (int i = 0; i < 3; ++i) {
        ada.poll(0.001);
        w.server.step(1);
    }
    w.server.stop();
}

void testServerRefused() {
    World w;
    CHECK(w.start(":memory:"));
    NetClient c;
    c.checkServersWith([](const std::string&, std::string&, std::string& why) {
        why = "not the server it was";
        return false;
    });
    CHECK(c.connect("127.0.0.1", w.server.localPort(), "Ada", 0, w.error, 0, kHome));
    CHECK(w.until({&c}, [&] { return c.state() == ConnectionState::Failed; }) && c.lastError() == "not the server it was");
    for (int i = 0; i < 20; ++i) w.server.step(1);
    CHECK(w.server.store().playerForToken(kHome, "Ada", 1) == 1);      // the server never heard of him
}

}  // namespace

int main() {
    const std::filesystem::path dir = testDirectory("wx_test_accounts");
    std::filesystem::create_directories(dir);
    testPasswords();
    testMessages();
    testEncryption();
    testKeyFile(dir);
    testIdentityFile(dir);
    testAccountOnTwoMachines(dir);
    testTooManyTries();
    testManyAtOnce();
    testLeavingIsCounted();
    testResetWhileHePlays(dir);
    testLeavingBeforeTheAnswer();
    testServerRefused();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (failures == 0) std::printf("accounts: all tests passed\n");
    return failures ? 1 : 0;
}

// The connection between the game and a server, encrypted: TLS 1.3 (OpenSSL) over the bytes that
// net/transport.h carries. No authority vouches for a server that anybody can run: it has a key of its
// own, made when it first starts, and the game remembers the key of each server it has joined
// (game/server_identity.h).
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace wx::net {

// The key of a server, kept in a file only its owner can read. Whoever has it can pass for the server.
class TlsIdentity {
public:
    // The key in the file at `path`, made and written there when there is none; with no path, a key for
    // this run only. Null, with `error`, when it cannot be read or kept.
    static std::shared_ptr<TlsIdentity> load(const std::string& path, std::string& error);
    ~TlsIdentity();
    // What the game knows the server by: the SHA-256 of its public key, in hexadecimal.
    const std::string& fingerprint() const { return fingerprint_; }

private:
    friend class TlsSession;
    TlsIdentity() = default;
    void* context_ = nullptr;      // SSL_CTX
    std::string fingerprint_;
};

// One end of an encrypted connection. It only turns bytes into others; the socket is not its business.
class TlsSession {
public:
    static std::unique_ptr<TlsSession> client();
    static std::unique_ptr<TlsSession> server(const TlsIdentity& identity);
    ~TlsSession();
    TlsSession(const TlsSession&) = delete;
    TlsSession& operator=(const TlsSession&) = delete;

    // Bytes come from the network; what they say is added to `plain`. False when they are not what the
    // other end of such a connection would send: the connection is over.
    bool receive(const uint8_t* data, size_t length, std::vector<uint8_t>& plain);
    bool send(const uint8_t* data, size_t length);      // only once ready()
    void takeOutgoing(std::vector<uint8_t>& wire);      // what is to be sent, added to `wire`
    bool ready() const { return ready_; }               // both ends have agreed on the keys
    std::string peerFingerprint() const;                // of the server, on the client, once ready()

private:
    TlsSession() = default;
    bool advance();
    void* ssl_ = nullptr;      // SSL, which owns the two buffers
    void* in_ = nullptr;       // BIO
    void* out_ = nullptr;
    bool ready_ = false;
};

std::string sha256Hex(const std::string& data);
std::string randomHex(size_t bytes);      // from the system's source; empty when it fails

// A password as it is kept: scrypt with a salt of its own, slow on purpose (some 0.1 s, 32 MB), and the
// settings it was made with. Empty when it could not be made.
std::string hashPassword(const std::string& password);
bool checkPassword(const std::string& password, const std::string& kept);

}  // namespace wx::net

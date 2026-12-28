// Non-blocking TCP socket and listener with length-prefixed framing, encrypted (net/tls.h).
#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "net/protocol.h"
#include "net/tls.h"

namespace wx::net {

struct Frame {
    MsgType type = MsgType::Hello;
    std::vector<uint8_t> payload;
};

enum class SocketState : uint8_t { Disconnected, Connecting, Connected, Failed };

class TcpSocket {
public:
    TcpSocket();
    ~TcpSocket();
    TcpSocket(const TcpSocket&) = delete;
    TcpSocket& operator=(const TcpSocket&) = delete;
    TcpSocket(TcpSocket&& o) noexcept;
    TcpSocket& operator=(TcpSocket&& o) noexcept;

    bool connectNonBlocking(const std::string& host, uint16_t port, std::string& error);
    static TcpSocket fromAcceptedFd(int fd, const TlsIdentity& identity);

    void checkConnectComplete();
    bool queueFrame(MsgType type, const std::vector<uint8_t>& payload);
    bool queueRawFrame(const uint8_t* frameData, size_t frameLen);
    bool flushSend();
    bool pumpRecv(std::vector<Frame>& outFrames);
    void close();

    int fd() const { return fd_; }
    SocketState state() const { return state_; }
    bool hasPendingSend() const { return sendOffset_ < sendBuf_.size() || wantsWrite(); }
    // Bytes wait for the network to take them. Frames queued before the two ends have agreed on their
    // keys wait for the other end instead.
    bool wantsWrite() const { return wireOffset_ < wire_.size(); }
    bool secure() const { return tls_ && tls_->ready(); }
    std::string serverFingerprint() const { return tls_ ? tls_->peerFingerprint() : std::string(); }
    const std::string& lastError() const { return lastError_; }

private:
    TcpSocket(int fd, SocketState state, std::unique_ptr<TlsSession> tls);
    bool fail(const std::string& why);

    int fd_ = -1;
    SocketState state_ = SocketState::Disconnected;
    std::unique_ptr<TlsSession> tls_;
    std::vector<uint8_t> wire_;         // encrypted, to be sent
    size_t wireOffset_ = 0;
    std::vector<uint8_t> sendBuf_;      // to be encrypted
    size_t sendOffset_ = 0;
    std::vector<uint8_t> recvBuf_;
    size_t recvOffset_ = 0;
    std::string lastError_;
};

class TcpListener {
public:
    TcpListener() = default;
    ~TcpListener();
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;
    TcpListener(TcpListener&& o) noexcept;
    TcpListener& operator=(TcpListener&& o) noexcept;

    // `identity`: the key by which the players will know the server.
    bool listen(const std::string& host, uint16_t port, std::shared_ptr<const TlsIdentity> identity, std::string& error);
    uint16_t localPort() const;
    std::optional<TcpSocket> acceptOne();
    void close();

    int fd() const { return fd_; }

private:
    int fd_ = -1;
    std::shared_ptr<const TlsIdentity> identity_;
};

}  // namespace wx::net

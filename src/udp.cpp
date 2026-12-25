#include "forkpoint/udp.h"
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
using Len = int;
static void startup() { static const bool once = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }(); (void)once; }
static void closeFd(uintptr_t fd) { closesocket((SOCKET)fd); }
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using Len = socklen_t;
static void startup() {}
static void closeFd(uintptr_t fd) { close((int)fd); }
#endif

namespace fp {
#ifdef _WIN32
static SOCKET native(uintptr_t fd) { return (SOCKET)fd; }
#else
static int native(uintptr_t fd) { return (int)fd; }
#endif

UdpSocket::UdpSocket(uint16_t port) {
    startup();
    auto fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    if (fd == INVALID_SOCKET) return;
    u_long on = 1;
    const bool nonBlocking = ioctlsocket(fd, FIONBIO, &on) == 0;
#else
    if (fd < 0) return;
    const bool nonBlocking = fcntl(fd, F_SETFL, O_NONBLOCK) == 0;
#endif
    fd_ = (uintptr_t)fd;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    ok_ = nonBlocking && bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
    if (!ok_) closeFd(fd_);
}
UdpSocket::~UdpSocket() { if (ok_) closeFd(fd_); }

void UdpSocket::sendTo(uint64_t address, const uint8_t* data, int size) {
    if (!ok_) return;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl((uint32_t)(address >> 16));
    a.sin_port = htons((uint16_t)address);
    // Failure is just loss, and the protocol already survives loss.
    (void)!sendto(native(fd_), reinterpret_cast<const char*>(data), (Len)size, 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
}
int UdpSocket::receive(uint64_t& from, uint8_t* data, int capacity) {
    if (!ok_) return -1;
    sockaddr_in a{};
    Len len = sizeof a;
    const auto n = recvfrom(native(fd_), reinterpret_cast<char*>(data), (Len)capacity, 0, reinterpret_cast<sockaddr*>(&a), &len);
    if (n < 0) {
        // "Port unreachable" from an earlier send, or an oversized datagram: skip it, keep reading.
#ifdef _WIN32
        const int e = WSAGetLastError();
        return e == WSAECONNRESET || e == WSAEMSGSIZE ? 0 : -1;
#else
        return errno == ECONNREFUSED || errno == EINTR ? 0 : -1;
#endif
    }
    from = (uint64_t)ntohl(a.sin_addr.s_addr) << 16 | ntohs(a.sin_port);
    return (int)n;
}
uint64_t resolve(const std::string& text, uint16_t port) {
    startup();
    std::string name = text;
    if (const size_t c = text.rfind(':'); c != std::string::npos) {
        name = text.substr(0, c);
        const int p = std::atoi(text.c_str() + c + 1);
        if (p < 1 || p > 65535) return 0;
        port = (uint16_t)p;
    }
    addrinfo hint{}, *found = nullptr;
    hint.ai_family = AF_INET;
    hint.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(name.c_str(), nullptr, &hint, &found) != 0 || !found) return 0;
    const uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(found);
    return (uint64_t)ip << 16 | port;
}
}  // namespace fp

#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace fw3::relay {

inline constexpr std::string_view version = "FW3RLY01";
inline constexpr std::size_t keySize = 32, idSize = 64;
using Key = std::array<char, keySize>;
using Id = std::array<char, idSize>;
inline constexpr std::string_view anyPeer = "0000000000000000000000000000000000000000000000000000000000000000";

enum class Role : char { wait = 'W', dial = 'D' };
enum class Service : char { files = 'F', remote = 'R', presence = 'P' };
enum class Reply : char { waiting = 'W', paired = 'P', unavailable = 'U', expired = 'E', busy = 'B', trial = 'T', direct = 'D' };

inline constexpr std::size_t requestSize = version.size() + 2 + 2 * idSize + keySize;
inline constexpr std::size_t replySize = 1 + idSize;
using RequestBytes = std::array<char, requestSize>;
using ReplyBytes = std::array<char, replySize>;

// This marker occupies the first bytes of a fresh nonce. Old relays treat it as random data.
inline constexpr std::string_view directMarker = "FW3TCP01", simultaneousMarker = "FW3TCP02";
inline constexpr std::size_t directAddressSize = 16, directPortSize = 2;
using DirectAddress = std::array<char, directAddressSize>;
using DirectOffer = std::array<char, directAddressSize + directPortSize + keySize>;
using DirectVote = std::array<char, 1 + keySize>;
inline constexpr unsigned minimumDirectPort = 1024;
inline constexpr std::size_t presenceContactLimit = 64, presenceCountSize = 2, presenceSequenceSize = 8;
using PresenceNotice = std::array<char, presenceSequenceSize + 1 + idSize>;

struct Request {
    Role role{};
    Service service{};
    Id device{}, peer{};
    Key nonce{};
};

bool valid_id(std::string_view id) noexcept;
bool decode_key(std::string_view text, Key& value) noexcept;
bool random_bytes(Key& bytes) noexcept;
void offer_direct(Request& request, unsigned port, bool simultaneous) noexcept;
bool supports_direct(const Request& request) noexcept;
bool supports_simultaneous(const Request& request) noexcept;
unsigned direct_port(const Request& request) noexcept;
unsigned direct_port(const DirectOffer& offer) noexcept;
DirectOffer direct_offer(const DirectAddress& address, unsigned port, const Key& cookie) noexcept;
Key direct_cookie(const DirectOffer& offer) noexcept;
DirectVote direct_vote(bool ready, const DirectOffer& offer) noexcept;
bool direct_hello(const Key& cookie, Role sender, Key& mac) noexcept;
bool proof(const Key& secret, char domain, const Key& challenge, const RequestBytes& request,
           std::span<const char> reply, Key& result) noexcept;
bool presence_proof(const Key& secret, char domain, const Key& challenge, const RequestBytes& request,
                    std::span<const char> payload, Key& result) noexcept;
bool matches(const Key& first, const Key& second) noexcept;
RequestBytes encode(const Request& request) noexcept;
bool decode(const RequestBytes& bytes, Request& request) noexcept;
ReplyBytes encode(Reply reply, std::string_view peer = {}) noexcept;

} // namespace fw3::relay

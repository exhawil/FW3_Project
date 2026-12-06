#include "relay_wire.hpp"

#include <algorithm>
#include <initializer_list>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#endif

namespace fw3::relay {

bool valid_id(std::string_view id) noexcept {
    return id.size() == idSize && id.find_first_not_of("0123456789abcdef") == id.npos;
}

bool decode_key(std::string_view text, Key& value) noexcept {
    if (!valid_id(text) || text == anyPeer) return false;
    constexpr std::string_view digits = "0123456789abcdef";
    for (size_t i = 0; i < value.size(); ++i)
        value[i] = static_cast<char>(digits.find(text[i * 2]) * 16 + digits.find(text[i * 2 + 1]));
    return true;
}

bool random_bytes(Key& bytes) noexcept {
#ifdef _WIN32
    return BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()),
                          BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
#else
    return RAND_bytes(reinterpret_cast<unsigned char*>(bytes.data()), static_cast<int>(bytes.size())) == 1;
#endif
}

namespace {
unsigned read_port(const char* port) noexcept {
    return (static_cast<unsigned char>(port[0]) << 8) | static_cast<unsigned char>(port[1]);
}
void put_port(char* output, unsigned port) noexcept {
    output[0] = static_cast<char>(port >> 8);
    output[1] = static_cast<char>(port & 0xff);
}
} // namespace

void offer_direct(Request& request, unsigned port, bool simultaneous) noexcept {
    const auto marker = simultaneous ? simultaneousMarker : directMarker;
    const auto out = std::copy(marker.begin(), marker.end(), request.nonce.begin());
    put_port(&*out, port);
}

bool supports_simultaneous(const Request& request) noexcept {
    return std::equal(simultaneousMarker.begin(), simultaneousMarker.end(), request.nonce.begin());
}

bool supports_direct(const Request& request) noexcept {
    if (!supports_simultaneous(request) &&
        !std::equal(directMarker.begin(), directMarker.end(), request.nonce.begin())) return false;
    return request.role == Role::dial ? direct_port(request) == 0 : direct_port(request) >= minimumDirectPort;
}

unsigned direct_port(const Request& request) noexcept {
    return read_port(request.nonce.data() + directMarker.size());
}

unsigned direct_port(const DirectOffer& offer) noexcept {
    return read_port(offer.data() + directAddressSize);
}

DirectOffer direct_offer(const DirectAddress& address, unsigned port, const Key& cookie) noexcept {
    DirectOffer offer{};
    std::copy(address.begin(), address.end(), offer.begin());
    put_port(offer.data() + directAddressSize, port);
    std::copy(cookie.begin(), cookie.end(), offer.end() - keySize);
    return offer;
}

Key direct_cookie(const DirectOffer& offer) noexcept {
    Key cookie{};
    std::copy(offer.end() - keySize, offer.end(), cookie.begin());
    return cookie;
}

DirectVote direct_vote(bool ready, const DirectOffer& offer) noexcept {
    DirectVote vote{};
    vote.front() = ready ? 'Y' : 'N';
    std::copy(offer.end() - keySize, offer.end(), vote.begin() + 1);
    return vote;
}

bool direct_hello(const Key& cookie, Role sender, Key& mac) noexcept {
    const Key empty{};
    const RequestBytes transcript{};
    return proof(cookie, sender == Role::wait ? 'W' : 'D', empty, transcript, {}, mac);
}

namespace {
bool hmac(const Key& secret, std::span<char> transcript, Key& result) noexcept {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0)
        return false;
    auto key = secret;
    const auto status = BCryptHash(algorithm, reinterpret_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()),
                                   reinterpret_cast<PUCHAR>(transcript.data()), static_cast<ULONG>(transcript.size()),
                                   reinterpret_cast<PUCHAR>(result.data()), static_cast<ULONG>(result.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return status >= 0;
#else
    unsigned written{};
    return HMAC(EVP_sha256(), secret.data(), static_cast<int>(secret.size()),
                reinterpret_cast<const unsigned char*>(transcript.data()), transcript.size(),
                reinterpret_cast<unsigned char*>(result.data()), &written) && written == result.size();
#endif
}

template<std::size_t capacity>
bool sign_payload(const Key& secret, char domain, const Key& challenge, const RequestBytes& request,
                  std::span<const char> payload, Key& result) noexcept {
    std::array<char, 1 + keySize + requestSize + capacity> transcript;
    transcript[0] = domain;
    auto out = std::copy(challenge.begin(), challenge.end(), transcript.begin() + 1);
    out = std::copy(request.begin(), request.end(), out);
    const auto end = std::copy(payload.begin(), payload.end(), out);
    return hmac(secret, {transcript.data(), static_cast<std::size_t>(end - transcript.begin())}, result);
}
} // namespace

bool proof(const Key& secret, char domain, const Key& challenge, const RequestBytes& request,
           std::span<const char> reply, Key& result) noexcept {
    const auto expected = domain == 'S' ? replySize : domain == 'O' ? sizeof(DirectOffer) :
                          domain == 'V' ? sizeof(DirectVote) : 0;
    return reply.size() == expected && std::string_view("CSOVWD").find(domain) != std::string_view::npos &&
           sign_payload<replySize>(secret, domain, challenge, request, reply, result);
}

bool presence_proof(const Key& secret, char domain, const Key& challenge, const RequestBytes& request,
                    std::span<const char> payload, Key& result) noexcept {
    if (domain == 'N')
        return payload.size() == PresenceNotice{}.size() &&
               sign_payload<PresenceNotice{}.size()>(secret, domain, challenge, request, payload, result);
    if (domain != 'L' || payload.size() < presenceCountSize) return false;
    const auto count = read_port(payload.data());
    return count <= presenceContactLimit && payload.size() == presenceCountSize + count * idSize &&
           sign_payload<presenceCountSize + presenceContactLimit * idSize>(
               secret, domain, challenge, request, payload, result);
}

bool matches(const Key& first, const Key& second) noexcept {
    unsigned difference = 0;
    for (size_t i = 0; i < first.size(); ++i)
        difference |= static_cast<unsigned char>(first[i]) ^ static_cast<unsigned char>(second[i]);
    return difference == 0;
}

RequestBytes encode(const Request& request) noexcept {
    RequestBytes bytes{};
    auto out = std::copy(version.begin(), version.end(), bytes.begin());
    *out++ = static_cast<char>(request.role);
    *out++ = static_cast<char>(request.service);
    out = std::copy(request.device.begin(), request.device.end(), out);
    out = std::copy(request.peer.begin(), request.peer.end(), out);
    std::copy(request.nonce.begin(), request.nonce.end(), out);
    return bytes;
}

bool decode(const RequestBytes& bytes, Request& request) noexcept {
    if (!std::equal(version.begin(), version.end(), bytes.begin())) return false;
    auto in = bytes.begin() + version.size();
    request.role = static_cast<Role>(*in++);
    request.service = static_cast<Service>(*in++);
    if ((request.role != Role::wait && request.role != Role::dial) ||
        (request.service != Service::files && request.service != Service::remote &&
         request.service != Service::presence)) return false;
    std::copy_n(in, idSize, request.device.begin());
    in += idSize;
    std::copy_n(in, idSize, request.peer.begin());
    in += idSize;
    std::copy_n(in, keySize, request.nonce.begin());
    const std::string_view device(request.device.data(), idSize), peer(request.peer.data(), idSize);
    return valid_id(device) && valid_id(peer) && device != anyPeer && device != peer &&
           (request.service != Service::presence || (request.role == Role::wait && peer == anyPeer)) &&
           (peer != anyPeer || request.role == Role::wait);
}

ReplyBytes encode(Reply reply, std::string_view peer) noexcept {
    ReplyBytes bytes{};
    bytes.front() = static_cast<char>(reply);
    if (peer.size() != idSize) peer = anyPeer;
    std::copy(peer.begin(), peer.end(), bytes.begin() + 1);
    return bytes;
}

} // namespace fw3::relay

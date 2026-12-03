#include "mail.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace mail {
namespace {

uint32_t word(std::string_view bytes, size_t offset) {
    uint32_t result{};
    for (size_t i = 0; i < 4; ++i)
        result |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[offset + i])) << (i * 8);
    return result;
}

constexpr auto crcTable = [] {
    std::array<uint32_t, 256> table{};
    for (unsigned i = 0; i < table.size(); ++i) {
        uint32_t crc = i;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
        table[i] = crc;
    }
    return table;
}();

constexpr std::string_view seed =
    "{\\rtf1\\ansi\\mac\\deff0\\deftab720{\\fonttbl;}{\\f0\\fnil \\froman \\fswiss \\fmodern "
    "\\fscript \\fdecor MS Sans SerifSymbolArialTimes New RomanCourier{\\colortbl\\red0\\green0\\blue0\r\n"
    "\\par \\pard\\plain\\f0\\fs20\\b\\i\\u\\tab\\tx";
static_assert(seed.size() == 207);

} // namespace

std::string decompress_rtf(std::string_view bytes) {
    if (bytes.size() < 16 || word(bytes, 0) != bytes.size() - 4)
        throw std::runtime_error("Invalid compressed RTF size");
    const auto outputSize = word(bytes, 4);
    const auto mode = word(bytes, 8), expectedCrc = word(bytes, 12);
    if (outputSize > maxMessageBytes) throw std::runtime_error("RTF exceeds message size limit");
    bytes.remove_prefix(16);
    if (mode == 0x414c454d) {
        if (expectedCrc || bytes.size() != outputSize) throw std::runtime_error("Invalid uncompressed RTF");
        return std::string(bytes);
    }
    if (mode != 0x75465a4c) throw std::runtime_error("Unknown RTF compression");

    uint32_t crc{};
    for (const unsigned char byte : bytes) crc = (crc >> 8) ^ crcTable[(crc ^ byte) & 0xff];
    if (crc != expectedCrc) throw std::runtime_error("Invalid compressed RTF checksum");

    constexpr size_t dictionarySize = 4096;
    std::array<char, dictionarySize> dictionary{};
    std::copy(seed.begin(), seed.end(), dictionary.begin());
    size_t write = seed.size();
    std::string output;
    output.reserve(std::min<size_t>(outputSize, bytes.size() * 4));
    const auto add = [&](char value) {
        if (output.size() == outputSize) throw std::runtime_error("RTF size does not match its header");
        output += value;
        dictionary[write] = value;
        write = (write + 1) % dictionarySize;
    };
    while (!bytes.empty()) {
        const auto mask = static_cast<unsigned char>(bytes.front());
        bytes.remove_prefix(1);
        for (unsigned bit = 0; bit < 8; ++bit) {
            if ((mask & (1u << bit)) == 0) {
                if (bytes.empty()) throw std::runtime_error("Truncated compressed RTF");
                add(bytes.front());
                bytes.remove_prefix(1);
                continue;
            }
            if (bytes.size() < 2) throw std::runtime_error("Truncated compressed RTF reference");
            const auto token = (static_cast<unsigned>(static_cast<unsigned char>(bytes[0])) << 8) |
                                static_cast<unsigned char>(bytes[1]);
            bytes.remove_prefix(2);
            auto offset = static_cast<size_t>(token >> 4);
            if (offset == write) {
                if (output.size() != outputSize) throw std::runtime_error("RTF size does not match its header");
                return output;
            }
            for (unsigned count = (token & 15) + 2; count; --count) {
                add(dictionary[offset]);
                offset = (offset + 1) % dictionarySize;
            }
        }
    }
    throw std::runtime_error("Compressed RTF terminator is missing");
}

} // namespace mail

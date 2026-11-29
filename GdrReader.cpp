#include "GdrReader.hpp"
#include "GdrV1.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>

namespace align {

namespace {

class Cursor {
public:
    Cursor(std::uint8_t const* data, std::size_t size)
        : m_data(data), m_size(size) {}

    bool raw(char* out, std::size_t size) {
        if (size > remaining()) return fail();
        std::memcpy(out, m_data + m_pos, size);
        m_pos += size;
        return true;
    }

    bool skip(std::uint64_t size) {
        if (size > remaining()) return fail();
        m_pos += static_cast<std::size_t>(size);
        return true;
    }

    bool varint(std::uint64_t& out) {
        std::uint64_t value = 0;
        int shift = 0;

        for (int i = 0; i < 10; ++i) {
            if (m_pos >= m_size) return fail();

            std::uint8_t byte = m_data[m_pos++];

            if (shift >= 64 || (shift == 63 && (byte & 0x7f) > 1))
                return fail();

            value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;

            if ((byte & 0x80) == 0) {
                out = value;
                return true;
            }

            shift += 7;
        }

        return fail();
    }

    bool varintInt(int& out) {
        std::uint64_t value = 0;
        if (!varint(value)) return false;

        // GDR serializes signed integers through its integral varint writer.
        // Negative 32-bit values therefore arrive sign-extended to 64 bits.
        if (value > 0x7fffffffULL && value < 0xffffffff80000000ULL)
            return fail();

        out = static_cast<std::int32_t>(static_cast<std::uint32_t>(value));
        return true;
    }

    bool varintBool(bool& out) {
        std::uint64_t value = 0;
        if (!varint(value)) return false;
        out = value != 0;
        return true;
    }

    bool string(std::string& out) {
        std::uint64_t length = 0;
        if (!varint(length) || length > remaining()) return fail();

        out.assign(
            reinterpret_cast<char const*>(m_data + m_pos),
            static_cast<std::size_t>(length)
        );
        m_pos += static_cast<std::size_t>(length);
        return true;
    }

    bool float32(float& out) {
        std::uint8_t bytes[4];
        if (!raw(reinterpret_cast<char*>(bytes), 4)) return false;

        std::uint32_t bits =
            (std::uint32_t(bytes[0]) << 24) |
            (std::uint32_t(bytes[1]) << 16) |
            (std::uint32_t(bytes[2]) << 8) |
            std::uint32_t(bytes[3]);

        std::memcpy(&out, &bits, sizeof(out));
        return true;
    }

    bool float64(double& out) {
        std::uint8_t bytes[8];
        if (!raw(reinterpret_cast<char*>(bytes), 8)) return false;

        std::uint64_t bits = 0;
        for (std::uint8_t byte : bytes)
            bits = (bits << 8) | byte;

        std::memcpy(&out, &bits, sizeof(out));
        return true;
    }

    bool empty() const { return m_pos >= m_size; }
    std::size_t remaining() const { return m_size - m_pos; }
    std::size_t position() const { return m_pos; }

private:
    bool fail() { m_failed = true; return false; }

    std::uint8_t const* m_data;
    std::size_t m_size;
    std::size_t m_pos = 0;
    bool m_failed = false;
};

} // namespace

bool readGdr2File(std::string const& path, GdrReplay& replay, std::string& error) {
    replay = GdrReplay{};

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "could not open file";
        return false;
    }

    std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>()
    );

    if (bytes.size() < 4 ||
        bytes[0] != 'G' || bytes[1] != 'D' || bytes[2] != 'R') {
        error = "not a GDR2 replay";
        return false;
    }

    Cursor cursor(bytes.data(), bytes.size());

    char magic[3];
    if (!cursor.raw(magic, 3) || std::memcmp(magic, "GDR", 3) != 0) {
        error = "invalid GDR2 magic";
        return false;
    }

    int version = 0;
    std::string inputTag;
    std::string description;
    float duration = 0.0f;
    int gameVersion = 0;
    int seed = 0;
    int coins = 0;
    bool ldm = false;
    bool platformer = false;
    int botVersion = 0;
    std::uint64_t levelId = 0;
    std::string botVersionText;
    std::uint64_t extensionSize = 0;
    std::uint64_t deathCount = 0;
    std::uint64_t inputCount = 0;
    std::uint64_t p1InputCount = 0;

    if (!cursor.varintInt(version) || !cursor.string(inputTag) ||
        !cursor.string(replay.author) || !cursor.string(description) ||
        !cursor.float32(duration) || !cursor.varintInt(gameVersion) ||
        !cursor.float64(replay.framerate) || !cursor.varintInt(seed) ||
        !cursor.varintInt(coins) || !cursor.varintBool(ldm) ||
        !cursor.varintBool(platformer) || !cursor.string(replay.botName) ||
        !cursor.varintInt(botVersion) || !cursor.varint(levelId) ||
        !cursor.string(replay.levelName)) {
        error = "GDR2 header truncated at offset " + std::to_string(cursor.position());
        return false;
    }

    if (version != 2) {
        error = "unsupported GDR version " + std::to_string(version);
        return false;
    }

    if (!std::isfinite(replay.framerate) || replay.framerate <= 0.0) {
        error = "GDR2 recording TPS is invalid";
        return false;
    }

    if (!cursor.varint(extensionSize) || !cursor.skip(extensionSize) ||
        !cursor.varint(deathCount)) {
        error = "GDR2 extension/death section truncated";
        return false;
    }

    if (deathCount > 10000000) {
        error = "GDR2 death count is unreasonably large";
        return false;
    }

    std::uint64_t accumulatedDeathFrame = 0;
    for (std::uint64_t i = 0; i < deathCount; ++i) {
        std::uint64_t delta = 0;
        if (!cursor.varint(delta)) {
            error = "GDR2 death list truncated";
            return false;
        }
        accumulatedDeathFrame += delta;
    }

    if (!cursor.varint(inputCount) || inputCount > 10000000 ||
        !cursor.varint(p1InputCount) || p1InputCount > inputCount) {
        error = "GDR2 input count/header is invalid or truncated";
        return false;
    }

    replay.inputs.reserve(static_cast<std::size_t>(inputCount));

    std::uint64_t previousFrame = 0;

    for (std::uint64_t i = 0; i < inputCount; ++i) {
        std::uint64_t packed = 0;
        if (!cursor.varint(packed)) {
            error = "GDR2 input list truncated at index " + std::to_string(i);
            return false;
        }

        std::uint64_t delta = platformer ? (packed >> 3) : (packed >> 1);
        if (delta > std::numeric_limits<std::uint32_t>::max() - previousFrame) {
            error = "GDR2 input frame exceeds the supported range";
            return false;
        }

        std::uint64_t frame = previousFrame + delta;
        GdrInput input;
        input.frame = static_cast<std::uint32_t>(frame);
        input.button = platformer
            ? static_cast<std::uint8_t>((packed >> 1) & 3u)
            : 1u;
        input.down = (packed & 1u) != 0;

        if (!inputTag.empty()) {
            std::uint64_t extension = 0;
            if (!cursor.varint(extension) || !cursor.skip(extension)) {
                error = "GDR2 input extension truncated";
                return false;
            }
        }

        input.player2 = (i >= p1InputCount);
        replay.inputs.push_back(input);
        previousFrame = input.frame;

        if (p1InputCount > 0 && i + 1 == p1InputCount)
            previousFrame = 0;
    }

    std::stable_sort(replay.inputs.begin(), replay.inputs.end(),
        [](GdrInput const& a, GdrInput const& b) {
            return a.frame < b.frame;
        });

    if (cursor.remaining() != 0) {
        error = "GDR2 file has unexpected trailing data";
        return false;
    }

    return true;
}

bool readGdrFile(std::string const& path, GdrReplay& replay, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "could not open GDR file";
        return false;
    }

    std::vector<std::uint8_t> bytes(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>()
    );

    if (bytes.size() >= 3 && bytes[0] == 'G' && bytes[1] == 'D' && bytes[2] == 'R')
        return readGdr2File(path, replay, error);

    return readGdrV1(bytes, replay, error);
}

} // namespace align

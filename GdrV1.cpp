#include "GdrV1.hpp"

#include <algorithm>
#include <cstring>

namespace align {

namespace {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    std::vector<std::pair<std::string, Value>> object;
};

class MsgPack {
public:
    MsgPack(std::uint8_t const* data, std::size_t size)
        : m_data(data), m_size(size) {}

    bool parse(Value& out) {
        if (m_pos >= m_size) return false;
        uint8_t t = m_data[m_pos++];

        if (t <= 0x7f) { out.type = Value::Type::Number; out.number = t; return true; }
        if (t >= 0xe0) { out.type = Value::Type::Number; out.number = static_cast<int8_t>(t); return true; }
        if (t >= 0xa0 && t <= 0xbf) return readString(t & 0x1f, out);
        if (t >= 0x90 && t <= 0x9f) return readArray(t & 0xf, out);
        if (t >= 0x80 && t <= 0x8f) return readObject(t & 0xf, out);

        switch (t) {
            case 0xc0: out.type = Value::Type::Null; return true;
            case 0xc2:
            case 0xc3: out.type = Value::Type::Bool; out.boolean = t == 0xc3; return true;
            case 0xca: return readFloat(out, 4);
            case 0xcb: return readFloat(out, 8);
            case 0xcc: return readUint(out, 1);
            case 0xcd: return readUint(out, 2);
            case 0xce: return readUint(out, 4);
            case 0xcf: return readUint(out, 8);
            case 0xd0: return readInt(out, 1);
            case 0xd1: return readInt(out, 2);
            case 0xd2: return readInt(out, 4);
            case 0xd3: return readInt(out, 8);
            case 0xd9: return readStringSize(1, out);
            case 0xda: return readStringSize(2, out);
            case 0xdb: return readStringSize(4, out);
            case 0xdc: return readArraySize(2, out);
            case 0xdd: return readArraySize(4, out);
            case 0xde: return readObjectSize(2, out);
            case 0xdf: return readObjectSize(4, out);
            default: return false;
        }
    }

private:
    bool raw(void* dst, size_t size) {
        if (size > m_size - m_pos) return false;
        std::memcpy(dst, m_data + m_pos, size);
        m_pos += size;
        return true;
    }

    bool readUint(Value& out, size_t size) {
        uint8_t b[8]{};
        if (!raw(b, size)) return false;
        uint64_t v = 0;
        for (size_t i = 0; i < size; ++i) v = (v << 8) | b[i];
        out.type = Value::Type::Number;
        out.number = static_cast<double>(v);
        return true;
    }

    bool readInt(Value& out, size_t size) {
        uint8_t b[8]{};
        if (!raw(b, size)) return false;
        uint64_t v = 0;
        for (size_t i = 0; i < size; ++i) v = (v << 8) | b[i];
        int64_t s = static_cast<int64_t>(v);
        if (size < 8 && (b[0] & 0x80)) s -= int64_t(1) << (size * 8);
        out.type = Value::Type::Number;
        out.number = static_cast<double>(s);
        return true;
    }

    bool readFloat(Value& out, size_t size) {
        if (size == 4) {
            uint8_t b[4];
            if (!raw(b, 4)) return false;
            uint32_t bits = (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) |
                            (uint32_t(b[2]) << 8) | b[3];
            float v = 0.f;
            std::memcpy(&v, &bits, 4);
            out.type = Value::Type::Number;
            out.number = v;
            return true;
        }
        uint8_t b[8];
        if (!raw(b, 8)) return false;
        uint64_t bits = 0;
        for (uint8_t x : b) bits = (bits << 8) | x;
        double v = 0.0;
        std::memcpy(&v, &bits, 8);
        out.type = Value::Type::Number;
        out.number = v;
        return true;
    }

    bool readLength(size_t size, uint64_t& length) {
        uint8_t b[8]{};
        if (!raw(b, size)) return false;
        length = 0;
        for (size_t i = 0; i < size; ++i) length = (length << 8) | b[i];
        return true;
    }

    bool readString(size_t length, Value& out) {
        if (length > m_size - m_pos) return false;
        out.type = Value::Type::String;
        out.string.assign(reinterpret_cast<char const*>(m_data + m_pos), length);
        m_pos += length;
        return true;
    }

    bool readStringSize(size_t size, Value& out) {
        uint64_t length = 0;
        if (!readLength(size, length)) return false;
        return readString(static_cast<size_t>(length), out);
    }

    bool readArray(size_t count, Value& out) {
        out.type = Value::Type::Array;
        out.array.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            Value item;
            if (!parse(item)) return false;
            out.array.push_back(std::move(item));
        }
        return true;
    }

    bool readArraySize(size_t size, Value& out) {
        uint64_t count = 0;
        if (!readLength(size, count) || count > m_size) return false;
        return readArray(static_cast<size_t>(count), out);
    }

    bool readObject(size_t count, Value& out) {
        out.type = Value::Type::Object;
        out.object.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            Value key, value;
            if (!parse(key) || key.type != Value::Type::String || !parse(value)) return false;
            out.object.emplace_back(std::move(key.string), std::move(value));
        }
        return true;
    }

    bool readObjectSize(size_t size, Value& out) {
        uint64_t count = 0;
        if (!readLength(size, count) || count > m_size) return false;
        return readObject(static_cast<size_t>(count), out);
    }

    std::uint8_t const* m_data;
    size_t m_size;
    size_t m_pos = 0;
};

Value const* findMember(Value const& value, char const* key) {
    if (value.type != Value::Type::Object) return nullptr;
    for (auto const& member : value.object)
        if (member.first == key) return &member.second;
    return nullptr;
}

} // namespace

bool readGdrV1(std::vector<std::uint8_t> const& bytes, GdrReplay& replay,
               std::string& error) {
    MsgPack msgpack(bytes.data(), bytes.size());
    Value root;

    if (!msgpack.parse(root) || root.type != Value::Type::Object) {
        error = "GDR v1 root is not a MessagePack object";
        return false;
    }

    if (auto framerate = findMember(root, "framerate");
        framerate && framerate->type == Value::Type::Number)
        replay.framerate = framerate->number;

    if (auto author = findMember(root, "author");
        author && author->type == Value::Type::String)
        replay.author = author->string;

    auto inputs = findMember(root, "inputs");
    if (!inputs || inputs->type != Value::Type::Array) {
        error = "GDR v1 has no inputs array";
        return false;
    }

    replay.inputs.clear();

    for (auto const& item : inputs->array) {
        if (item.type != Value::Type::Object) continue;

        GdrInput input;

        if (auto frame = findMember(item, "frame");
            frame && frame->type == Value::Type::Number)
            input.frame = static_cast<uint32_t>(std::clamp(frame->number, 0.0, 4294967295.0));

        if (auto button = findMember(item, "btn");
            button && button->type == Value::Type::Number)
            input.button = static_cast<uint8_t>(std::clamp(button->number, 0.0, 3.0));

        if (auto player2 = findMember(item, "2p");
            player2 && player2->type == Value::Type::Bool)
            input.player2 = player2->boolean;

        if (auto down = findMember(item, "down"); down) {
            if (down->type == Value::Type::Bool)
                input.down = down->boolean;
            else if (down->type == Value::Type::Number)
                input.down = down->number != 0.0;
        }

        replay.inputs.push_back(input);
    }

    std::stable_sort(replay.inputs.begin(), replay.inputs.end(),
        [](GdrInput const& a, GdrInput const& b) { return a.frame < b.frame; });

    return true;
}

} // namespace align

#include "GdrV1.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstring>
#include <regex>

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
        std::uint8_t t = m_data[m_pos++];

        if (t <= 0x7f) { out.type = Value::Type::Number; out.number = t; return true; }
        if (t >= 0xe0) { out.type = Value::Type::Number; out.number = static_cast<std::int8_t>(t); return true; }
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
    bool raw(void* dst, std::size_t size) {
        if (size > m_size - m_pos) return false;
        std::memcpy(dst, m_data + m_pos, size);
        m_pos += size;
        return true;
    }

    bool readUint(Value& out, std::size_t size) {
        std::uint8_t b[8]{};
        if (!raw(b, size)) return false;
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < size; ++i) v = (v << 8) | b[i];
        out.type = Value::Type::Number;
        out.number = static_cast<double>(v);
        return true;
    }

    bool readInt(Value& out, std::size_t size) {
        std::uint8_t b[8]{};
        if (!raw(b, size)) return false;
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < size; ++i) v = (v << 8) | b[i];
        std::int64_t s = static_cast<std::int64_t>(v);
        if (size < 8 && (b[0] & 0x80)) s -= std::int64_t(1) << (size * 8);
        out.type = Value::Type::Number;
        out.number = static_cast<double>(s);
        return true;
    }

    bool readFloat(Value& out, std::size_t size) {
        if (size == 4) {
            std::uint8_t b[4];
            if (!raw(b, 4)) return false;
            std::uint32_t bits = (std::uint32_t(b[0]) << 24) | (std::uint32_t(b[1]) << 16) |
                                 (std::uint32_t(b[2]) << 8) | b[3];
            float v = 0.f;
            std::memcpy(&v, &bits, 4);
            out.type = Value::Type::Number;
            out.number = v;
            return true;
        }
        std::uint8_t b[8];
        if (!raw(b, 8)) return false;
        std::uint64_t bits = 0;
        for (std::uint8_t x : b) bits = (bits << 8) | x;
        double v = 0.0;
        std::memcpy(&v, &bits, 8);
        out.type = Value::Type::Number;
        out.number = v;
        return true;
    }

    bool readLength(std::size_t size, std::uint64_t& length) {
        std::uint8_t b[8]{};
        if (!raw(b, size)) return false;
        length = 0;
        for (std::size_t i = 0; i < size; ++i) length = (length << 8) | b[i];
        return true;
    }

    bool readString(std::size_t length, Value& out) {
        if (length > m_size - m_pos) return false;
        out.type = Value::Type::String;
        out.string.assign(reinterpret_cast<char const*>(m_data + m_pos), length);
        m_pos += length;
        return true;
    }

    bool readStringSize(std::size_t size, Value& out) {
        std::uint64_t length = 0;
        if (!readLength(size, length) || length > m_size - m_pos) return false;
        return readString(static_cast<std::size_t>(length), out);
    }

    bool readArray(std::size_t count, Value& out) {
        if (count > m_size) return false;
        out.type = Value::Type::Array;
        out.array.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            Value item;
            if (!parse(item)) return false;
            out.array.push_back(std::move(item));
        }
        return true;
    }

    bool readArraySize(std::size_t size, Value& out) {
        std::uint64_t count = 0;
        if (!readLength(size, count) || count > m_size) return false;
        return readArray(static_cast<std::size_t>(count), out);
    }

    bool readObject(std::size_t count, Value& out) {
        if (count > m_size) return false;
        out.type = Value::Type::Object;
        out.object.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            Value key, value;
            if (!parse(key) || key.type != Value::Type::String || !parse(value)) return false;
            out.object.emplace_back(std::move(key.string), std::move(value));
        }
        return true;
    }

    bool readObjectSize(std::size_t size, Value& out) {
        std::uint64_t count = 0;
        if (!readLength(size, count) || count > m_size) return false;
        return readObject(static_cast<std::size_t>(count), out);
    }

    std::uint8_t const* m_data;
    std::size_t m_size;
    std::size_t m_pos = 0;
};

Value const* findMember(Value const& value, char const* key) {
    if (value.type != Value::Type::Object) return nullptr;
    for (auto const& member : value.object)
        if (member.first == key) return &member.second;
    return nullptr;
}

bool parseJsonNumber(std::string const& object, char const* key, double& out) {
    std::regex pattern(std::string("\"") + key +
        R"("\s*:\s*(-?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?))",
        std::regex::icase);
    std::smatch match;
    if (!std::regex_search(object, match, pattern)) return false;
    try {
        out = std::stod(match[1].str());
        return true;
    } catch (...) {
        return false;
    }
}

bool parseJsonBool(std::string const& object, char const* key, bool& out) {
    std::regex pattern(std::string("\"") + key + R"("\s*:\s*(true|false|0|1))",
        std::regex::icase);
    std::smatch match;
    if (!std::regex_search(object, match, pattern)) return false;
    std::string value = match[1].str();
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    out = value == "true" || value == "1";
    return true;
}

bool parseJsonString(std::string const& object, char const* key, std::string& out) {
    std::string patternText = "\"" + std::string(key) + "\"\\s*:\\s*\"((?:\\\\.|[^\"\\\\])*)\"";
    std::regex pattern(patternText, std::regex::icase);
    std::smatch match;
    if (!std::regex_search(object, match, pattern)) return false;

    out.clear();
    std::string raw = match[1].str();
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char escaped = raw[++i];
            switch (escaped) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                default: out += escaped; break;
            }
        } else {
            out += raw[i];
        }
    }
    return true;
}

bool readGdrV1Json(std::string const& json, GdrReplay& replay, std::string& error) {
    double number = 0.0;
    if (parseJsonNumber(json, "framerate", number)) {
        if (!std::isfinite(number) || number <= 0.0) {
            error = "GDR v1 JSON has an invalid framerate";
            return false;
        }
        replay.framerate = number;
    }
    parseJsonString(json, "author", replay.author);

    std::regex inputsPattern(R"("inputs"\s*:\s*\[)", std::regex::icase);
    std::smatch inputsMatch;
    if (!std::regex_search(json, inputsMatch, inputsPattern)) {
        error = "GDR v1 JSON has no inputs array";
        return false;
    }

    std::size_t pos = static_cast<std::size_t>(inputsMatch.position() + inputsMatch.length());
    bool inString = false;
    bool escaped = false;
    int objectDepth = 0;
    std::size_t objectStart = std::string::npos;
    replay.inputs.clear();

    for (; pos < json.size(); ++pos) {
        char c = json[pos];
        if (inString) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') inString = false;
            continue;
        }
        if (c == '"') { inString = true; continue; }
        if (c == '{') {
            if (objectDepth++ == 0) objectStart = pos;
        } else if (c == '}') {
            if (objectDepth > 0 && --objectDepth == 0 && objectStart != std::string::npos) {
                std::string item = json.substr(objectStart, pos - objectStart + 1);
                GdrInput input;
                double value = 0.0;

                if (!parseJsonNumber(item, "frame", value) ||
                    !std::isfinite(value) || value < 0.0 ||
                    value > 4294967295.0 || std::floor(value) != value) {
                    error = "GDR v1 JSON contains an invalid input frame";
                    return false;
                }
                input.frame = static_cast<std::uint32_t>(value);

                if (!parseJsonNumber(item, "btn", value) ||
                    !std::isfinite(value) || value < 0.0 || value > 3.0 ||
                    std::floor(value) != value) {
                    error = "GDR v1 JSON contains an invalid button index";
                    return false;
                }
                input.button = static_cast<std::uint8_t>(value);

                parseJsonBool(item, "2p", input.player2);
                if (!parseJsonBool(item, "down", input.down)) {
                    if (!parseJsonNumber(item, "down", value) ||
                        (value != 0.0 && value != 1.0)) {
                        error = "GDR v1 JSON contains an invalid button state";
                        return false;
                    }
                    input.down = value == 1.0;
                }
                replay.inputs.push_back(input);
                objectStart = std::string::npos;
            }
        } else if (c == ']' && objectDepth == 0) {
            break;
        }
    }

    if (objectDepth != 0) {
        error = "GDR v1 JSON inputs array is truncated";
        return false;
    }
    if (replay.inputs.empty()) {
        error = "GDR v1 JSON contains no input records";
        return false;
    }

    std::stable_sort(replay.inputs.begin(), replay.inputs.end(),
        [](GdrInput const& a, GdrInput const& b) { return a.frame < b.frame; });
    return true;
}

} // namespace

bool readGdrV1(std::vector<std::uint8_t> const& bytes, GdrReplay& replay,
               std::string& error) {
    replay = GdrReplay{};

    auto first = std::find_if(bytes.begin(), bytes.end(),
        [](std::uint8_t c) { return !std::isspace(static_cast<unsigned char>(c)); });
    if (first != bytes.end() && *first == '{') {
        std::string json(bytes.begin(), bytes.end());
        return readGdrV1Json(json, replay, error);
    }

    MsgPack msgpack(bytes.data(), bytes.size());
    Value root;

    if (!msgpack.parse(root) || root.type != Value::Type::Object) {
        error = "GDR v1 root is not a valid MessagePack object";
        return false;
    }

    if (auto framerate = findMember(root, "framerate");
        framerate && framerate->type == Value::Type::Number) {
        if (!std::isfinite(framerate->number) || framerate->number <= 0.0) {
            error = "GDR v1 has an invalid framerate";
            return false;
        }
        replay.framerate = framerate->number;
    }

    if (auto author = findMember(root, "author");
        author && author->type == Value::Type::String)
        replay.author = author->string;

    auto inputs = findMember(root, "inputs");
    if (!inputs || inputs->type != Value::Type::Array) {
        error = "GDR v1 has no inputs array";
        return false;
    }

    for (auto const& item : inputs->array) {
        if (item.type != Value::Type::Object) continue;

        GdrInput input;
        auto frame = findMember(item, "frame");
        auto button = findMember(item, "btn");
        auto down = findMember(item, "down");

        if (!frame || frame->type != Value::Type::Number ||
            !std::isfinite(frame->number) || frame->number < 0.0 ||
            frame->number > 4294967295.0 || std::floor(frame->number) != frame->number) {
            error = "GDR v1 contains an invalid input frame";
            return false;
        }
        input.frame = static_cast<std::uint32_t>(frame->number);

        if (!button || button->type != Value::Type::Number ||
            !std::isfinite(button->number) || button->number < 0.0 ||
            button->number > 3.0 || std::floor(button->number) != button->number) {
            error = "GDR v1 contains an invalid button index";
            return false;
        }
        input.button = static_cast<std::uint8_t>(button->number);

        if (auto player2 = findMember(item, "2p"); player2) {
            if (player2->type != Value::Type::Bool) {
                error = "GDR v1 contains invalid player metadata";
                return false;
            }
            input.player2 = player2->boolean;
        }

        if (!down || (down->type != Value::Type::Bool &&
                      down->type != Value::Type::Number) ||
            (down->type == Value::Type::Number &&
             down->number != 0.0 && down->number != 1.0)) {
            error = "GDR v1 contains an invalid button state";
            return false;
        }
        input.down = down->type == Value::Type::Bool
            ? down->boolean : down->number == 1.0;

        replay.inputs.push_back(input);
    }

    if (replay.inputs.empty()) {
        error = "GDR v1 contains no valid input records";
        return false;
    }

    std::stable_sort(replay.inputs.begin(), replay.inputs.end(),
        [](GdrInput const& a, GdrInput const& b) { return a.frame < b.frame; });
    return true;
}

} // namespace align

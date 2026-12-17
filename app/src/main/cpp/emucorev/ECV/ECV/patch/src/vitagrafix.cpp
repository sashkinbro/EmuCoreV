// EmuCoreV: reader for the @FPS feature of VitaGrafix patchlists.
//
// The value syntax follows the VitaGrafix 5 interpreter: raw hex bytes ("F7EE000A r"), integers, floats,
// infix math, "." to concatenate bytes, RAW * n to repeat them, data type functions (uint8, fl32, ...)
// and the Thumb/ARM encoders the @FPS patches use. Anything else makes the whole game section unsupported.

#include <patch/vitagrafix.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <sstream>

namespace vitagrafix {
namespace {

enum class Type { Raw, Unsigned, Signed, Float };

struct Value {
    Type type = Type::Unsigned;
    uint32_t u = 0;
    int32_t i = 0;
    float f = 0.0f;
    std::vector<uint8_t> raw;
};

Value make_unsigned(uint32_t v) {
    Value out;
    out.type = Type::Unsigned;
    out.u = v;
    return out;
}

Value make_signed(int32_t v) {
    Value out;
    out.type = Type::Signed;
    out.i = v;
    return out;
}

Value make_float(float v) {
    Value out;
    out.type = Type::Float;
    out.f = v;
    return out;
}

Value make_raw(std::vector<uint8_t> bytes) {
    Value out;
    out.type = Type::Raw;
    out.raw = std::move(bytes);
    return out;
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string trim(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    const auto last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

class Evaluator {
public:
    Evaluator(const std::string &text, int vblank)
        : text_(text)
        , vblank_(vblank) {}

    std::optional<std::vector<uint8_t>> run() {
        auto value = parse_binary(0);
        if (!value)
            return std::nullopt;
        skip_ws();
        if (pos_ != text_.size())
            return fail("unexpected text");
        return to_bytes(*value);
    }

    const std::string &error() const { return error_; }

private:
    const std::string &text_;
    const int vblank_;
    size_t pos_ = 0;
    std::string error_;

    std::nullopt_t fail(const std::string &why) {
        if (error_.empty())
            error_ = why + " at column " + std::to_string(pos_ + 1);
        return std::nullopt;
    }

    void skip_ws() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_])))
            ++pos_;
    }

    char peek() {
        skip_ws();
        return pos_ < text_.size() ? text_[pos_] : '\0';
    }

    // Primitives become their 32-bit little-endian representation; raw stays as it is.
    static std::vector<uint8_t> to_bytes(const Value &value, size_t size = 4) {
        if (value.type == Type::Raw)
            return value.raw;
        uint32_t bits = 0;
        switch (value.type) {
        case Type::Unsigned: bits = value.u; break;
        case Type::Signed: bits = static_cast<uint32_t>(value.i); break;
        case Type::Float: std::memcpy(&bits, &value.f, sizeof(bits)); break;
        case Type::Raw: break;
        }
        std::vector<uint8_t> out;
        for (size_t n = 0; n < size; ++n)
            out.push_back(static_cast<uint8_t>((bits >> (8 * (n % 4))) & 0xFF));
        return out;
    }

    static Value cast(const Value &value, Type type) {
        if (value.type == type)
            return value;
        switch (type) {
        case Type::Float:
            return make_float(value.type == Type::Signed ? static_cast<float>(value.i) : static_cast<float>(value.u));
        case Type::Signed:
            return make_signed(value.type == Type::Float ? static_cast<int32_t>(value.f) : static_cast<int32_t>(value.u));
        case Type::Unsigned:
            return make_unsigned(value.type == Type::Float ? static_cast<uint32_t>(value.f) : static_cast<uint32_t>(value.i));
        case Type::Raw:
            return make_raw(to_bytes(value));
        }
        return value;
    }

    static bool is_number(const Value &value) { return value.type != Type::Raw; }

    static std::optional<uint32_t> as_integer(const Value &value) {
        if (value.type == Type::Unsigned)
            return value.u;
        if (value.type == Type::Signed && value.i >= 0)
            return static_cast<uint32_t>(value.i);
        return std::nullopt;
    }

    static int precedence(const std::string &op) {
        if (op == ".")
            return 5;
        if (op == "|")
            return 6;
        if (op == "^")
            return 7;
        if (op == "&")
            return 8;
        if (op == "<<" || op == ">>")
            return 9;
        if (op == "+" || op == "-")
            return 10;
        if (op == "*" || op == "/" || op == "%")
            return 11;
        return -1;
    }

    std::string peek_operator() {
        skip_ws();
        if (pos_ >= text_.size())
            return {};
        const std::string two = text_.substr(pos_, 2);
        if (two == "<<" || two == ">>")
            return two;
        const char c = text_[pos_];
        if (std::strchr(".|^&+-*/%", c))
            return std::string(1, c);
        return {};
    }

    std::optional<Value> parse_binary(int min_precedence) {
        auto lhs = parse_unary();
        if (!lhs)
            return std::nullopt;
        while (true) {
            const std::string op = peek_operator();
            const int prec = op.empty() ? -1 : precedence(op);
            if (prec < 0 || prec < min_precedence)
                return lhs;
            pos_ += op.size();
            auto rhs = parse_binary(prec + 1);
            if (!rhs)
                return std::nullopt;
            auto combined = apply(op, *lhs, *rhs);
            if (!combined)
                return std::nullopt;
            lhs = std::move(combined);
        }
    }

    std::optional<Value> apply(const std::string &op, Value lhs, Value rhs) {
        if (op == ".") {
            auto bytes = to_bytes(lhs);
            const auto tail = to_bytes(rhs);
            bytes.insert(bytes.end(), tail.begin(), tail.end());
            return make_raw(std::move(bytes));
        }
        if (op == "*" && (lhs.type == Type::Raw || rhs.type == Type::Raw)) {
            const Value &bytes = lhs.type == Type::Raw ? lhs : rhs;
            const Value &count = lhs.type == Type::Raw ? rhs : lhs;
            const auto n = as_integer(count);
            if (!n || *n == 0 || *n > 64 || count.type == Type::Raw)
                return fail("bad byte repeat");
            std::vector<uint8_t> out;
            for (uint32_t k = 0; k < *n; ++k)
                out.insert(out.end(), bytes.raw.begin(), bytes.raw.end());
            return make_raw(std::move(out));
        }
        if (!is_number(lhs) || !is_number(rhs))
            return fail("math on raw bytes");

        Type type = Type::Unsigned;
        if (lhs.type == Type::Float || rhs.type == Type::Float)
            type = Type::Float;
        else if (lhs.type == Type::Signed || rhs.type == Type::Signed)
            type = Type::Signed;
        lhs = cast(lhs, type);
        rhs = cast(rhs, type);

        const bool bitwise = op == "|" || op == "^" || op == "&" || op == "<<" || op == ">>" || op == "%";
        if (type == Type::Float) {
            if (bitwise)
                return fail("bitwise math on a float");
            if (op == "+")
                return make_float(lhs.f + rhs.f);
            if (op == "-")
                return make_float(lhs.f - rhs.f);
            if (op == "*")
                return make_float(lhs.f * rhs.f);
            if (rhs.f == 0.0f)
                return fail("division by zero");
            return make_float(lhs.f / rhs.f);
        }
        if (type == Type::Signed) {
            const int64_t a = lhs.i;
            const int64_t b = rhs.i;
            if ((op == "/" || op == "%") && b == 0)
                return fail("division by zero");
            if (op == "+")
                return make_signed(static_cast<int32_t>(a + b));
            if (op == "-")
                return make_signed(static_cast<int32_t>(a - b));
            if (op == "*")
                return make_signed(static_cast<int32_t>(a * b));
            if (op == "/")
                return make_signed(static_cast<int32_t>(a / b));
            if (op == "%")
                return make_signed(static_cast<int32_t>(a % b));
            if (op == "|")
                return make_signed(static_cast<int32_t>(a | b));
            if (op == "^")
                return make_signed(static_cast<int32_t>(a ^ b));
            if (op == "&")
                return make_signed(static_cast<int32_t>(a & b));
            if (b < 0 || b > 31)
                return fail("bad shift");
            return make_signed(op == "<<" ? static_cast<int32_t>(static_cast<uint32_t>(a) << b) : static_cast<int32_t>(a >> b));
        }
        const uint32_t a = lhs.u;
        const uint32_t b = rhs.u;
        if ((op == "/" || op == "%") && b == 0)
            return fail("division by zero");
        if (op == "+")
            return make_unsigned(a + b);
        if (op == "-")
            return make_unsigned(a - b);
        if (op == "*")
            return make_unsigned(a * b);
        if (op == "/")
            return make_unsigned(a / b);
        if (op == "%")
            return make_unsigned(a % b);
        if (op == "|")
            return make_unsigned(a | b);
        if (op == "^")
            return make_unsigned(a ^ b);
        if (op == "&")
            return make_unsigned(a & b);
        if (b > 31)
            return fail("bad shift");
        return make_unsigned(op == "<<" ? a << b : a >> b);
    }

    std::optional<Value> parse_unary() {
        const char c = peek();
        if (c == '-' || c == '+') {
            // A sign directly before a digit is part of the number (VitaGrafix immediates); otherwise negate.
            if (pos_ + 1 < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_ + 1])))
                return parse_number();
            ++pos_;
            auto operand = parse_unary();
            if (!operand)
                return std::nullopt;
            if (c == '+')
                return operand;
            if (operand->type == Type::Float)
                return make_float(-operand->f);
            if (operand->type == Type::Raw)
                return fail("negated raw bytes");
            const Value as_signed = cast(*operand, Type::Signed);
            return make_signed(-as_signed.i);
        }
        return parse_primary();
    }

    bool raw_ahead() const {
        size_t p = pos_;
        while (p < text_.size() && (std::isxdigit(static_cast<unsigned char>(text_[p])) || std::isspace(static_cast<unsigned char>(text_[p]))))
            ++p;
        return p < text_.size() && (text_[p] == 'r' || text_[p] == 'R');
    }

    std::optional<Value> parse_raw() {
        std::vector<uint8_t> bytes;
        while (pos_ < text_.size() && std::isxdigit(static_cast<unsigned char>(text_[pos_]))) {
            if (pos_ + 1 >= text_.size() || !std::isxdigit(static_cast<unsigned char>(text_[pos_ + 1])))
                return fail("odd number of hex digits");
            bytes.push_back(static_cast<uint8_t>(std::strtoul(text_.substr(pos_, 2).c_str(), nullptr, 16)));
            pos_ += 2;
            skip_ws();
            if (bytes.size() > 256)
                return fail("raw value too long");
        }
        if (pos_ < text_.size() && (text_[pos_] == 'r' || text_[pos_] == 'R'))
            ++pos_;
        if (bytes.empty())
            return fail("empty raw value");
        return make_raw(std::move(bytes));
    }

    std::optional<Value> parse_number() {
        const char *start = text_.c_str() + pos_;
        size_t digits = pos_;
        if (text_[digits] == '+' || text_[digits] == '-')
            ++digits;
        while (digits < text_.size() && std::isdigit(static_cast<unsigned char>(text_[digits])))
            ++digits;
        bool decimal = digits < text_.size() && text_[digits] == '.'
            && digits + 1 < text_.size() && std::isdigit(static_cast<unsigned char>(text_[digits + 1]));
        if (!decimal) {
            size_t after = digits;
            while (after < text_.size() && std::isspace(static_cast<unsigned char>(text_[after])))
                ++after;
            decimal = after < text_.size() && (text_[after] == 'f' || text_[after] == 'F')
                && (after + 1 >= text_.size() || !std::isalnum(static_cast<unsigned char>(text_[after + 1])));
        }
        char *end = nullptr;
        if (decimal) {
            const float value = std::strtof(start, &end);
            if (end == start)
                return fail("bad number");
            pos_ += static_cast<size_t>(end - start);
            skip_ws();
            if (pos_ < text_.size() && (text_[pos_] == 'f' || text_[pos_] == 'F')
                && (pos_ + 1 >= text_.size() || !std::isalnum(static_cast<unsigned char>(text_[pos_ + 1]))))
                ++pos_;
            return make_float(value);
        }
        if (*start == '-' || *start == '+') {
            const long value = std::strtol(start, &end, 0);
            if (end == start)
                return fail("bad number");
            pos_ += static_cast<size_t>(end - start);
            return make_signed(static_cast<int32_t>(value));
        }
        const unsigned long value = std::strtoul(start, &end, 0);
        if (end == start)
            return fail("bad number");
        pos_ += static_cast<size_t>(end - start);
        return make_unsigned(static_cast<uint32_t>(value));
    }

    std::optional<std::vector<Value>> parse_arguments(size_t count) {
        if (peek() != '(')
            return fail("expected (");
        ++pos_;
        std::vector<Value> args;
        while (true) {
            auto value = parse_binary(0);
            if (!value)
                return std::nullopt;
            args.push_back(std::move(*value));
            const char c = peek();
            if (c == ',') {
                ++pos_;
                continue;
            }
            if (c == ')') {
                ++pos_;
                break;
            }
            return fail("expected , or )");
        }
        if (args.size() != count)
            return fail("wrong argument count");
        return args;
    }

    std::optional<Value> raw_of(const Value &value, Type type, size_t size) {
        if (value.type == Type::Raw)
            return fail("data type of raw bytes");
        return make_raw(to_bytes(cast(value, type), size));
    }

    std::optional<Value> encode_t1_mov(const Value &reg, const Value &imm) {
        const auto r = as_integer(reg);
        const auto v = as_integer(imm);
        if (!r || !v || *r > 7 || *v > 0xFF)
            return fail("t1_mov operand out of range");
        return make_raw({ static_cast<uint8_t>(*v), static_cast<uint8_t>(0x20 | *r) });
    }

    std::optional<Value> encode_a1_mov(const Value &setflags, const Value &reg, const Value &imm) {
        const auto s = as_integer(setflags);
        const auto r = as_integer(reg);
        const auto v = as_integer(imm);
        if (!s || !r || !v || *r > 15)
            return fail("a1_mov operand out of range");
        // ARM modified immediate: an 8-bit value rotated right by an even amount.
        std::optional<uint32_t> imm12;
        for (uint32_t rot = 0; rot < 16 && !imm12; ++rot) {
            const uint32_t shift = rot * 2;
            const uint32_t unrotated = shift == 0 ? *v : ((*v << shift) | (*v >> (32 - shift)));
            if (unrotated <= 0xFF)
                imm12 = (rot << 8) | unrotated;
        }
        if (!imm12)
            return fail("a1_mov immediate cannot be encoded");
        const uint32_t instruction = 0xE3A00000u | ((*s > 0 ? 1u : 0u) << 20) | (*r << 12) | *imm12;
        return make_raw(to_bytes(make_unsigned(instruction)));
    }

    std::optional<Value> parse_primary() {
        const char c = peek();
        if (c == '\0')
            return fail("expected a value");
        if (c == '(') {
            ++pos_;
            auto inner = parse_binary(0);
            if (!inner)
                return std::nullopt;
            if (peek() != ')')
                return fail("expected )");
            ++pos_;
            return inner;
        }
        if (std::isxdigit(static_cast<unsigned char>(c)) && raw_ahead())
            return parse_raw();
        if (std::isdigit(static_cast<unsigned char>(c)))
            return parse_number();
        if (!std::isalpha(static_cast<unsigned char>(c)) && c != '_')
            return fail("unexpected character");

        const size_t start = pos_;
        while (pos_ < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[pos_])) || text_[pos_] == '_'))
            ++pos_;
        const std::string name = lower(text_.substr(start, pos_ - start));

        if (name == "vblank")
            return make_unsigned(static_cast<uint32_t>(vblank_));
        if (name == "nop")
            return make_raw({ 0x00, 0xBF });
        if (name == "pi")
            return make_float(3.14159265358979f);
        if (name == "e")
            return make_float(2.71828182845905f);

        static const char *one_arg[] = { "ceil", "floor", "round", "abs", "sqrt", "int8", "int16", "int32", "uint8",
            "uint16", "uint32", "fl32", "int", "uint", "float", "raw", "bytes" };
        static const char *two_args[] = { "min", "max", "pow", "t1_mov" };
        size_t arity = 0;
        for (const char *candidate : one_arg)
            if (name == candidate)
                arity = 1;
        for (const char *candidate : two_args)
            if (name == candidate)
                arity = 2;
        if (name == "a1_mov")
            arity = 3;
        if (arity == 0)
            return fail("unsupported token '" + name + "'");

        auto args = parse_arguments(arity);
        if (!args)
            return std::nullopt;
        Value &a = (*args)[0];

        if (name == "t1_mov")
            return encode_t1_mov(a, (*args)[1]);
        if (name == "a1_mov")
            return encode_a1_mov(a, (*args)[1], (*args)[2]);
        if (name == "raw" || name == "bytes")
            return make_raw(to_bytes(a));
        if (name == "uint8")
            return raw_of(a, Type::Unsigned, 1);
        if (name == "uint16")
            return raw_of(a, Type::Unsigned, 2);
        if (name == "uint32")
            return raw_of(a, Type::Unsigned, 4);
        if (name == "int8")
            return raw_of(a, Type::Signed, 1);
        if (name == "int16")
            return raw_of(a, Type::Signed, 2);
        if (name == "int32")
            return raw_of(a, Type::Signed, 4);
        if (name == "fl32")
            return raw_of(a, Type::Float, 4);

        if (a.type == Type::Raw)
            return fail("math on raw bytes");
        if (name == "int")
            return cast(a, Type::Signed);
        if (name == "uint")
            return cast(a, Type::Unsigned);
        if (name == "float")
            return cast(a, Type::Float);
        if (name == "ceil" || name == "floor" || name == "round" || name == "sqrt") {
            if (a.type != Type::Float)
                return name == "sqrt" ? make_float(std::sqrt(cast(a, Type::Float).f)) : a;
            if (name == "ceil")
                return make_float(std::ceil(a.f));
            if (name == "floor")
                return make_float(std::floor(a.f));
            if (name == "round")
                return make_float(std::round(a.f));
            return make_float(std::sqrt(a.f));
        }
        if (name == "abs") {
            if (a.type == Type::Float)
                return make_float(std::fabs(a.f));
            if (a.type == Type::Signed)
                return make_signed(a.i < 0 ? -a.i : a.i);
            return a;
        }
        Value b = (*args)[1];
        if (b.type == Type::Raw)
            return fail("math on raw bytes");
        if (name == "pow")
            return make_float(std::pow(cast(a, Type::Float).f, cast(b, Type::Float).f));
        Type type = Type::Unsigned;
        if (a.type == Type::Float || b.type == Type::Float)
            type = Type::Float;
        else if (a.type == Type::Signed || b.type == Type::Signed)
            type = Type::Signed;
        a = cast(a, type);
        b = cast(b, type);
        const bool take_a = name == "min"
            ? (type == Type::Float ? a.f <= b.f : type == Type::Signed ? a.i <= b.i : a.u <= b.u)
            : (type == Type::Float ? a.f >= b.f : type == Type::Signed ? a.i >= b.i : a.u >= b.u);
        return take_a ? a : b;
    }
};

struct Header {
    std::string title_id;
    std::string self;
    uint32_t nid = 0;
};

std::optional<Header> parse_header(const std::string &line) {
    const auto close = line.find(']');
    if (line.empty() || line[0] != '[' || close == std::string::npos)
        return std::nullopt;
    std::vector<std::string> parts;
    std::stringstream stream(line.substr(1, close - 1));
    std::string part;
    while (std::getline(stream, part, ','))
        parts.push_back(trim(part));
    if (parts.empty() || parts[0].empty())
        return std::nullopt;
    Header header;
    header.title_id = parts[0];
    header.self = parts.size() > 1 ? parts[1] : "eboot.bin";
    if (parts.size() > 2 && !parts[2].empty())
        header.nid = static_cast<uint32_t>(std::strtoul(parts[2].c_str(), nullptr, 0));
    return header;
}

} // namespace

bool evaluate(const std::string &expression, int vblank, std::vector<uint8_t> &bytes, std::string *error) {
    Evaluator evaluator(expression, vblank);
    auto result = evaluator.run();
    if (!result) {
        if (error)
            *error = evaluator.error();
        return false;
    }
    bytes = std::move(*result);
    return true;
}

LookupResult find_fps_patches(const std::string &patchlist, const std::string &title_id, const std::string &self_name,
    uint32_t module_nid, int vblank, FpsPatchSet &out, std::string *error) {
    out = {};
    const std::string wanted_title = lower(title_id);
    const std::string wanted_self = lower(self_name);

    std::vector<Header> group;
    bool group_has_content = false;
    bool group_matches = false;
    std::string feature;
    bool found_fps_line = false;

    auto fail = [&](size_t line_number, const std::string &why) {
        if (error)
            *error = "line " + std::to_string(line_number) + ": " + why;
        out = {};
        return LookupResult::Unsupported;
    };

    std::stringstream stream(patchlist);
    std::string raw_line;
    size_t line_number = 0;
    while (std::getline(stream, raw_line)) {
        ++line_number;
        std::string line = raw_line;
        if (const auto comment = line.find('#'); comment != std::string::npos)
            line.erase(comment);
        line = trim(line);
        if (line.empty())
            continue;

        if (line[0] == '[') {
            // Headers that follow each other share the patches below them.
            if (group_has_content) {
                group.clear();
                group_has_content = false;
                group_matches = false;
            }
            feature.clear();
            if (const auto header = parse_header(line)) {
                group.push_back(*header);
                if (lower(header->title_id) == wanted_title && lower(header->self) == wanted_self
                    && (header->nid == 0 || header->nid == module_nid))
                    group_matches = true;
            }
            continue;
        }

        group_has_content = true;
        if (line[0] == '@') {
            feature = lower(line);
            continue;
        }
        if (!group_matches || feature != "@fps")
            continue;

        found_fps_line = true;
        if (line[0] == '>') {
            const std::string hook = lower(line.substr(1));
            if (hook.rfind("scedisplaysetframebuf_withwait", 0) == 0) {
                if (vblank >= 2)
                    out.setbuf_wait_vblanks = 2;
            } else if (hook.rfind("scectrlreadbufferpositive_peekpatched", 0) == 0
                || hook.rfind("scectrlreadbufferpositive2_peekpatched", 0) == 0) {
                if (vblank == 1)
                    out.ctrl_read_as_peek = true;
            } else {
                return fail(line_number, "unsupported hook " + line);
            }
            continue;
        }

        const auto colon = line.find(':');
        const auto space = line.find_first_of(" \t");
        if (colon == std::string::npos || space == std::string::npos || colon > space)
            return fail(line_number, "bad patch line");
        char *end = nullptr;
        const std::string seg_text = line.substr(0, colon);
        const unsigned long seg = std::strtoul(seg_text.c_str(), &end, 10);
        if (end == seg_text.c_str() || *end != '\0' || seg > 255)
            return fail(line_number, "bad segment");
        const std::string offset_text = line.substr(colon + 1, space - colon - 1);
        const unsigned long offset = std::strtoul(offset_text.c_str(), &end, 0);
        if (end == offset_text.c_str() || *end != '\0')
            return fail(line_number, "bad offset");

        Patch patch;
        patch.seg = static_cast<uint8_t>(seg);
        patch.offset = static_cast<uint32_t>(offset);
        std::string why;
        if (!evaluate(line.substr(space + 1), vblank, patch.values, &why))
            return fail(line_number, why);
        if (patch.values.empty())
            return fail(line_number, "empty value");
        out.patches.push_back(std::move(patch));
    }

    if (!found_fps_line)
        return LookupResult::NoPatch;
    return LookupResult::Found;
}

} // namespace vitagrafix

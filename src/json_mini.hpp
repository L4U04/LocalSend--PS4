#pragma once
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace json {

struct Value {
    enum Type { NUL, BOOL, INT, DOUBLE, STRING, ARRAY, OBJECT };
    Type type = NUL;
    bool b = false;
    int64_t i = 0;
    double d = 0.0;
    std::string s;
    std::vector<Value> arr;
    std::map<std::string, Value> obj;

    bool is_object() const { return type == OBJECT; }
    bool is_string() const { return type == STRING; }
    bool is_int() const { return type == INT; }
    bool is_bool() const { return type == BOOL; }

    bool has(const std::string& k) const {
        return type == OBJECT && obj.find(k) != obj.end();
    }

    const Value& get(const std::string& k) const {
        static const Value empty;
        if (type != OBJECT) return empty;
        auto it = obj.find(k);
        return it == obj.end() ? empty : it->second;
    }

    std::string as_string(const std::string& def = "") const {
        return type == STRING ? s : def;
    }

    int64_t as_int(int64_t def = 0) const {
        if (type == INT) return i;
        if (type == DOUBLE) return static_cast<int64_t>(d);
        return def;
    }

    bool as_bool(bool def = false) const {
        return type == BOOL ? b : def;
    }
};

inline std::string escape_string(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

class Parser {
public:
    explicit Parser(const std::string& src) : m_src(src), m_pos(0) {}

    bool parse(Value& out) {
        skip_ws();
        if (!parse_value(out)) return false;
        skip_ws();
        return m_pos == m_src.size();
    }

private:
    const std::string& m_src;
    size_t m_pos;

    void skip_ws() {
        while (m_pos < m_src.size() && std::isspace(static_cast<unsigned char>(m_src[m_pos])))
            ++m_pos;
    }

    bool match(const char* lit) {
        size_t n = std::strlen(lit);
        if (m_pos + n <= m_src.size() && m_src.compare(m_pos, n, lit) == 0) {
            m_pos += n;
            return true;
        }
        return false;
    }

    bool parse_value(Value& out) {
        skip_ws();
        if (m_pos >= m_src.size()) return false;
        char c = m_src[m_pos];
        if (c == '{') return parse_object(out);
        if (c == '[') return parse_array(out);
        if (c == '"') {
            out.type = Value::STRING;
            return parse_string(out.s);
        }
        if (c == 't' && match("true")) { out.type = Value::BOOL; out.b = true; return true; }
        if (c == 'f' && match("false")) { out.type = Value::BOOL; out.b = false; return true; }
        if (c == 'n' && match("null")) { out.type = Value::NUL; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parse_number(out);
        return false;
    }

    bool parse_string(std::string& out) {
        if (m_pos >= m_src.size() || m_src[m_pos] != '"') return false;
        ++m_pos;
        out.clear();
        while (m_pos < m_src.size()) {
            char c = m_src[m_pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_pos >= m_src.size()) return false;
                char e = m_src[m_pos++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (m_pos + 4 > m_src.size()) return false;
                        unsigned int cp = 0;
                        for (int k = 0; k < 4; ++k) {
                            char h = m_src[m_pos++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                            else return false;
                        }
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(Value& out) {
        size_t start = m_pos;
        if (m_src[m_pos] == '-') ++m_pos;
        bool is_float = false;
        while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        if (m_pos < m_src.size() && m_src[m_pos] == '.') {
            is_float = true;
            ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        if (m_pos < m_src.size() && (m_src[m_pos] == 'e' || m_src[m_pos] == 'E')) {
            is_float = true;
            ++m_pos;
            if (m_pos < m_src.size() && (m_src[m_pos] == '+' || m_src[m_pos] == '-')) ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        std::string tok = m_src.substr(start, m_pos - start);
        if (is_float) {
            out.type = Value::DOUBLE;
            out.d = std::strtod(tok.c_str(), nullptr);
        } else {
            out.type = Value::INT;
            out.i = std::strtoll(tok.c_str(), nullptr, 10);
        }
        return true;
    }

    bool parse_array(Value& out) {
        out.type = Value::ARRAY;
        ++m_pos;
        skip_ws();
        if (m_pos < m_src.size() && m_src[m_pos] == ']') { ++m_pos; return true; }
        while (m_pos < m_src.size()) {
            Value elem;
            if (!parse_value(elem)) return false;
            out.arr.push_back(std::move(elem));
            skip_ws();
            if (m_pos < m_src.size() && m_src[m_pos] == ',') { ++m_pos; continue; }
            if (m_pos < m_src.size() && m_src[m_pos] == ']') { ++m_pos; return true; }
            return false;
        }
        return false;
    }

    bool parse_object(Value& out) {
        out.type = Value::OBJECT;
        ++m_pos;
        skip_ws();
        if (m_pos < m_src.size() && m_src[m_pos] == '}') { ++m_pos; return true; }
        while (m_pos < m_src.size()) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (m_pos >= m_src.size() || m_src[m_pos] != ':') return false;
            ++m_pos;
            Value val;
            if (!parse_value(val)) return false;
            out.obj[std::move(key)] = std::move(val);
            skip_ws();
            if (m_pos < m_src.size() && m_src[m_pos] == ',') { ++m_pos; continue; }
            if (m_pos < m_src.size() && m_src[m_pos] == '}') { ++m_pos; return true; }
            return false;
        }
        return false;
    }
};

inline bool parse(const std::string& src, Value& out) {
    Parser p(src);
    return p.parse(out);
}

} // namespace json

// SpectroCraft - a STEP file (ISO 10303-21) read into memory; see include/StepFile.h
#include "StepFile.h"
#include <cmath>
#include <cstring>

namespace sc::step
{
namespace
{
const Value kNoValue {};
const std::string kEmpty;

bool isKeywordStart (char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '!'; }
bool isKeywordChar (char c) noexcept { return isKeywordStart (c) || (c >= '0' && c <= '9') || c == '-'; }
bool isDigit (char c) noexcept { return c >= '0' && c <= '9'; }

int hexValue (char c) noexcept
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

void appendUtf8 (std::string& out, uint32_t cp)
{
    if (cp < 0x80) out += (char) cp;
    else if (cp < 0x800) { out += (char) (0xc0 | (cp >> 6)); out += (char) (0x80 | (cp & 0x3f)); }
    else if (cp < 0x10000) { out += (char) (0xe0 | (cp >> 12)); out += (char) (0x80 | ((cp >> 6) & 0x3f)); out += (char) (0x80 | (cp & 0x3f)); }
    else if (cp < 0x110000)
    {
        out += (char) (0xf0 | (cp >> 18)); out += (char) (0x80 | ((cp >> 12) & 0x3f));
        out += (char) (0x80 | ((cp >> 6) & 0x3f)); out += (char) (0x80 | (cp & 0x3f));
    }
}

/** 10^e for the number parser (exact up to 1e22). */
double pow10 (int e)
{
    static const double table[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
                                    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22 };
    if (e >= 0 && e <= 22) return table[e];
    if (e < 0 && e >= -22) return 1.0 / table[-e];
    return std::pow (10.0, (double) e);
}
} // namespace

std::string decodeString (std::string_view s)
{
    std::string out;
    out.reserve (s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if (c == '\'' && i + 1 < s.size() && s[i + 1] == '\'') { out += '\''; ++i; continue; }
        if (c != '\\' || i + 1 >= s.size()) { out += c; continue; }
        const char d = s[i + 1];
        if (d == '\\') { out += '\\'; ++i; continue; }
        if (d == 'X' && i + 2 < s.size() && s[i + 2] == '\\')
        {
            // \X\hh: one ISO 8859-1 character
            if (i + 4 < s.size() && hexValue (s[i + 3]) >= 0 && hexValue (s[i + 4]) >= 0)
            {
                appendUtf8 (out, (uint32_t) (hexValue (s[i + 3]) * 16 + hexValue (s[i + 4])));
                i += 4;
                continue;
            }
        }
        if (d == 'X' && i + 3 < s.size() && (s[i + 2] == '2' || s[i + 2] == '4') && s[i + 3] == '\\')
        {
            // \X2\ (UTF-16, 4 hex digits each) or \X4\ (8 hex digits each) up to \X0\ .
            const size_t width = s[i + 2] == '2' ? 4 : 8;
            size_t j = i + 4;
            uint32_t pendingHigh = 0;
            while (j + width <= s.size() && s[j] != '\\')
            {
                uint32_t cp = 0;
                bool ok = true;
                for (size_t k = 0; k < width; ++k)
                {
                    const int h = hexValue (s[j + k]);
                    ok = ok && h >= 0;
                    cp = cp * 16 + (uint32_t) (h < 0 ? 0 : h);
                }
                if (! ok) break;
                j += width;
                if (width == 4 && cp >= 0xd800 && cp < 0xdc00) { pendingHigh = cp; continue; }
                if (width == 4 && cp >= 0xdc00 && cp < 0xe000 && pendingHigh != 0)
                {
                    cp = 0x10000 + ((pendingHigh - 0xd800) << 10) + (cp - 0xdc00);
                    pendingHigh = 0;
                }
                appendUtf8 (out, cp);
            }
            // the closing \X0\ .
            if (j + 3 < s.size() && s.compare (j, 4, "\\X0\\") == 0) j += 4;
            i = j - 1;
            continue;
        }
        if (d == 'S' && i + 3 < s.size() && s[i + 2] == '\\')
        {
            appendUtf8 (out, (uint32_t) (unsigned char) s[i + 3] + 128u);   // \S\c: the upper half of ISO 8859
            i += 3;
            continue;
        }
        if (d == 'P' && i + 3 < s.size() && s[i + 3] == '\\') { i += 3; continue; }   // \P?\ : a code page, ignored
        if (d == 'N' && i + 2 < s.size() && s[i + 2] == '\\') { out += '\n'; i += 2; continue; }
        out += c;
    }
    return out;
}

//==============================================================================
/** The reader: a cursor over the text, filling a File. */
class Parser
{
public:
    Parser (File& f, std::string_view text, const std::function<bool (double)>& progress)
        : file (f), s (text), n (text.size()), progressFn (progress) {}

    bool run (std::string& error)
    {
        skip();
        if (! startsWith ("ISO-10303-21"))
        {
            error = "Not a STEP file (no ISO-10303-21 header).";
            return false;
        }
        const size_t header = find ("HEADER;");
        if (header != std::string_view::npos)
        {
            pos = header + 7;
            readHeader();
        }
        file.byNumber_.reserve (n / 48);
        file.entities.reserve (n / 48);
        file.values.reserve (n / 8);
        bool anyData = false;
        // a file may hold several DATA sections (edition 3); read them all
        for (size_t from = pos;;)
        {
            const size_t data = findSection (from, "DATA");
            if (data == std::string_view::npos) break;
            anyData = true;
            pos = data;
            if (! readData (error)) return false;
            from = pos;
        }
        if (! anyData)
        {
            error = "Not a STEP file (no DATA section).";
            return false;
        }
        if (file.entities.empty())
        {
            error = "The STEP file holds no entity.";
            return false;
        }
        return true;
    }

private:
    File& file;
    std::string_view s;
    size_t n = 0, pos = 0;
    const std::function<bool (double)>& progressFn;
    std::vector<Value> scratch;
    size_t nextProgress = 0;

    char peek() const noexcept { return pos < n ? s[pos] : '\0'; }
    bool startsWith (std::string_view w) const noexcept { return s.substr (pos, w.size()) == w; }
    size_t find (std::string_view w) const noexcept { return s.find (w, pos); }

    /** The position just past "DATA" followed by ';' or '(' (a named section), from `from`. */
    size_t findSection (size_t from, std::string_view name) const
    {
        for (size_t at = s.find (name, from); at != std::string_view::npos; at = s.find (name, at + 1))
        {
            // a whole word, at a statement's start (after ';' and spaces)
            if (at > 0 && isKeywordChar (s[at - 1])) continue;
            size_t j = at + name.size();
            while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\r' || s[j] == '\n')) ++j;
            if (j < n && s[j] == ';') return j + 1;
            if (j < n && s[j] == '(')
            {
                // DATA ('name', ('SCHEMA')); : skip its parameters
                int depth = 0;
                for (; j < n; ++j)
                {
                    if (s[j] == '\'') { for (++j; j < n && ! (s[j] == '\'' && (j + 1 >= n || s[j + 1] != '\'')); ++j) if (s[j] == '\'') ++j; continue; }
                    if (s[j] == '(') ++depth;
                    else if (s[j] == ')' && --depth == 0) break;
                }
                while (j < n && s[j] != ';') ++j;
                return j < n ? j + 1 : std::string_view::npos;
            }
        }
        return std::string_view::npos;
    }

    void skip() noexcept
    {
        while (pos < n)
        {
            const char c = s[pos];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') { ++pos; continue; }
            if (c == '/' && pos + 1 < n && s[pos + 1] == '*')
            {
                const size_t end = s.find ("*/", pos + 2);
                pos = end == std::string_view::npos ? n : end + 2;
                continue;
            }
            break;
        }
    }

    /** Past the next ';' outside strings (an instance that could not be read). */
    void skipStatement() noexcept
    {
        while (pos < n)
        {
            const char c = s[pos++];
            if (c == ';') return;
            if (c == '\'')
                while (pos < n)
                {
                    if (s[pos] == '\'')
                    {
                        if (pos + 1 < n && s[pos + 1] == '\'') { pos += 2; continue; }
                        ++pos;
                        break;
                    }
                    ++pos;
                }
        }
    }

    std::string_view keyword() noexcept
    {
        const size_t start = pos;
        while (pos < n && isKeywordChar (s[pos])) ++pos;
        return s.substr (start, pos - start);
    }

    bool number (double& v, bool& integer) noexcept
    {
        const size_t start = pos;
        bool negative = false;
        if (peek() == '+' || peek() == '-') { negative = peek() == '-'; ++pos; }
        uint64_t mantissa = 0;
        int digits = 0, exponent = 0;
        bool any = false;
        while (pos < n && isDigit (s[pos]))
        {
            any = true;
            if (digits < 19) { mantissa = mantissa * 10 + (uint64_t) (s[pos] - '0'); if (mantissa > 0) ++digits; }
            else ++exponent;
            ++pos;
        }
        integer = true;
        if (pos < n && s[pos] == '.')
        {
            integer = false;
            ++pos;
            while (pos < n && isDigit (s[pos]))
            {
                any = true;
                if (digits < 19) { mantissa = mantissa * 10 + (uint64_t) (s[pos] - '0'); if (mantissa > 0) ++digits; --exponent; }
                ++pos;
            }
        }
        if (! any) { pos = start; return false; }
        if (pos < n && (s[pos] == 'E' || s[pos] == 'e'))
        {
            const size_t mark = pos;
            ++pos;
            bool negExp = false;
            if (peek() == '+' || peek() == '-') { negExp = peek() == '-'; ++pos; }
            if (pos < n && isDigit (s[pos]))
            {
                int e = 0;
                while (pos < n && isDigit (s[pos])) { if (e < 100000) e = e * 10 + (s[pos] - '0'); ++pos; }
                exponent += negExp ? -e : e;
                integer = false;
            }
            else
                pos = mark;
        }
        double d = (double) mantissa;
        if (exponent != 0 && mantissa != 0)
        {
            if (exponent < -300) d = d * pow10 (exponent + 30) * 1e-30;   // keep subnormal-range values finite
            else d *= pow10 (exponent);
        }
        v = negative ? -d : d;
        return true;
    }

    bool stringValue (Value& v)
    {
        // at the opening quote
        ++pos;
        const size_t start = pos;
        bool escaped = false;
        while (pos < n)
        {
            if (s[pos] == '\'')
            {
                if (pos + 1 < n && s[pos + 1] == '\'') { escaped = true; pos += 2; continue; }
                break;
            }
            if (s[pos] == '\\') escaped = true;
            ++pos;
        }
        if (pos >= n) return false;
        const auto raw = s.substr (start, pos - start);
        ++pos;
        v.kind = Value::Kind::String;
        v.index = (int64_t) file.strings.size();
        file.strings.push_back (escaped ? decodeString (raw) : std::string (raw));
        return true;
    }

    bool value (Value& v)
    {
        skip();
        const char c = peek();
        switch (c)
        {
            case '$': ++pos; v.kind = Value::Kind::Null; return true;
            case '*': ++pos; v.kind = Value::Kind::Derived; return true;
            case '#':
            {
                ++pos;
                double d = 0.0;
                bool integer = true;
                if (! number (d, integer)) return false;
                v.kind = Value::Kind::Ref;
                v.index = (int64_t) d;
                return true;
            }
            case '\'': return stringValue (v);
            case '"':
            {
                ++pos;
                const size_t start = pos;
                while (pos < n && s[pos] != '"') ++pos;
                if (pos >= n) return false;
                v.kind = Value::Kind::Binary;
                v.index = (int64_t) file.strings.size();
                file.strings.emplace_back (s.substr (start, pos - start));
                ++pos;
                return true;
            }
            case '.':
            {
                if (pos + 1 < n && isDigit (s[pos + 1])) break;   // a real such as .5
                ++pos;
                const size_t start = pos;
                while (pos < n && s[pos] != '.' && isKeywordChar (s[pos])) ++pos;
                if (peek() != '.') return false;
                v.kind = Value::Kind::Enum;
                v.index = (int64_t) file.strings.size();
                file.strings.emplace_back (s.substr (start, pos - start));
                ++pos;
                return true;
            }
            case '(': return list (v);
            default: break;
        }
        if (isDigit (c) || c == '+' || c == '-' || c == '.')
        {
            double d = 0.0;
            bool integer = true;
            if (! number (d, integer)) return false;
            v.kind = integer ? Value::Kind::Integer : Value::Kind::Real;
            v.number = d;
            return true;
        }
        if (isKeywordStart (c))
        {
            // a typed value: KEYWORD(value)
            const auto k = keyword();
            skip();
            if (peek() != '(') return false;
            Value inner;
            if (! list (inner)) return false;
            v.kind = Value::Kind::Typed;
            v.count = file.intern (k);
            // its value: the only item, else the whole list (copied first: push_back may move the pool)
            const Value held = inner.count == 1 ? file.values[(size_t) inner.index] : inner;
            v.index = (int64_t) file.values.size();
            file.values.push_back (held);
            return true;
        }
        return false;
    }

    /** A parenthesised list, its items moved together into file.values. */
    bool list (Value& v)
    {
        if (peek() != '(') return false;
        ++pos;
        const size_t mark = scratch.size();
        skip();
        if (peek() == ')')
            ++pos;
        else
            for (;;)
            {
                Value item;
                if (! value (item)) { scratch.resize (mark); return false; }
                scratch.push_back (item);
                skip();
                const char c = peek();
                if (c == ',') { ++pos; continue; }
                if (c == ')') { ++pos; break; }
                scratch.resize (mark);
                return false;
            }
        v.kind = Value::Kind::List;
        v.index = (int64_t) file.values.size();
        v.count = (uint32_t) (scratch.size() - mark);
        file.values.insert (file.values.end(), scratch.begin() + (std::ptrdiff_t) mark, scratch.end());
        scratch.resize (mark);
        return true;
    }

    bool partOf (uint32_t type)
    {
        Value params;
        if (! list (params)) return false;
        file.parts.push_back ({ type, (uint32_t) params.index, params.count });
        return true;
    }

    void readHeader()
    {
        for (;;)
        {
            skip();
            if (pos >= n || startsWith ("ENDSEC")) break;
            const auto k = keyword();
            skip();
            Value params;
            if (k.empty() || ! list (params)) { skipStatement(); continue; }
            skip();
            if (peek() == ';') ++pos;
            const auto textAt = [this, &params] (size_t i) -> std::string
            {
                if (i >= params.count) return {};
                const Value& p = file.values[(size_t) params.index + i];
                if (p.kind == Value::Kind::String) return file.strings[(size_t) p.index];
                if (p.kind == Value::Kind::List && p.count > 0)
                {
                    const Value& first = file.values[(size_t) p.index];
                    if (first.kind == Value::Kind::String) return file.strings[(size_t) first.index];
                }
                return {};
            };
            if (k == "FILE_SCHEMA") file.schema_ = textAt (0);
            else if (k == "FILE_NAME") { file.headerName_ = textAt (0); file.system_ = textAt (5); }
        }
        // the header's values are not the data's
        file.values.clear();
        file.strings.clear();
    }

    bool readData (std::string& error)
    {
        for (;;)
        {
            skip();
            if (pos >= n) return true;   // no ENDSEC: what was read is kept
            if (progressFn && pos >= nextProgress)
            {
                nextProgress = pos + (1u << 20);
                if (! progressFn ((double) pos / (double) n)) { error = "Stopped."; return false; }
            }
            const char c = peek();
            if (c == 'E' && startsWith ("ENDSEC"))
            {
                pos += 6;
                skip();
                if (peek() == ';') ++pos;
                return true;
            }
            if (c != '#') { ++file.skipped_; skipStatement(); continue; }
            ++pos;
            double num = 0.0;
            bool integer = true;
            if (! number (num, integer)) { ++file.skipped_; skipStatement(); continue; }
            skip();
            if (peek() != '=') { ++file.skipped_; skipStatement(); continue; }
            ++pos;
            skip();
            Entity e;
            e.number = (int64_t) num;
            e.firstPart = (uint32_t) file.parts.size();
            bool ok = true;
            if (peek() == '(')
            {
                // complex: (TYPE(...) TYPE(...) ...)
                ++pos;
                for (;;)
                {
                    skip();
                    if (peek() == ')') { ++pos; break; }
                    const auto k = keyword();
                    skip();
                    if (k.empty() || ! partOf (file.intern (k))) { ok = false; break; }
                }
            }
            else
            {
                const auto k = keyword();
                skip();
                ok = ! k.empty() && partOf (file.intern (k));
            }
            skip();
            if (! ok || peek() != ';')
            {
                file.parts.resize (e.firstPart);
                ++file.skipped_;
                skipStatement();
                continue;
            }
            ++pos;
            e.numParts = (uint32_t) file.parts.size() - e.firstPart;
            if (e.numParts == 0) { ++file.skipped_; continue; }
            file.byNumber_[e.number] = (uint32_t) file.entities.size();
            file.entities.push_back (e);
        }
    }
};

//==============================================================================
bool File::parse (std::string_view text, std::string& error, const std::function<bool (double)>& progress)
{
    *this = File();
    Parser p (*this, text, progress);
    return p.run (error);
}

uint32_t File::intern (std::string_view name)
{
    if (const auto it = keywordIds_.find (name); it != keywordIds_.end()) return it->second;
    std::string upper (name);
    for (auto& c : upper) if (c >= 'a' && c <= 'z') c = (char) (c - 'a' + 'A');
    if (upper != name)
        if (const auto it = keywordIds_.find (upper); it != keywordIds_.end())
        {
            keywordIds_.emplace (std::string (name), it->second);
            return it->second;
        }
    const auto id = (uint32_t) keywords_.size();
    keywords_.push_back (upper);
    keywordIds_.emplace (upper, id);
    if (upper != name) keywordIds_.emplace (std::string (name), id);
    return id;
}

uint32_t File::keyword (std::string_view name) const
{
    const auto it = keywordIds_.find (name);
    return it != keywordIds_.end() ? it->second : kNoKeyword;
}

const std::string& File::keywordName (uint32_t id) const
{
    return id < keywords_.size() ? keywords_[id] : kEmpty;
}

const Entity* File::entity (int64_t number) const
{
    const auto it = byNumber_.find (number);
    return it != byNumber_.end() ? &entities[it->second] : nullptr;
}

const Part* File::part (const Entity& e, uint32_t type) const noexcept
{
    if (type == kNoKeyword) return nullptr;
    for (uint32_t i = 0; i < e.numParts; ++i)
        if (parts[e.firstPart + i].type == type) return &parts[e.firstPart + i];
    return nullptr;
}

const Value& File::param (const Part& p, size_t i) const noexcept
{
    return i < p.count ? values[p.first + i] : kNoValue;
}

const Value& File::item (const Value& list, size_t i) const noexcept
{
    return list.kind == Value::Kind::List && i < list.count ? values[(size_t) list.index + i] : kNoValue;
}

double File::number (const Value& v, double fallback) const noexcept
{
    if (v.isNumber()) return v.number;
    if (v.kind == Value::Kind::Typed && v.index >= 0 && (size_t) v.index < values.size())
    {
        const Value& inner = values[(size_t) v.index];
        if (inner.isNumber()) return inner.number;
    }
    return fallback;
}

const std::string& File::text (const Value& v) const noexcept
{
    if ((v.kind == Value::Kind::String || v.kind == Value::Kind::Enum || v.kind == Value::Kind::Binary)
        && v.index >= 0 && (size_t) v.index < strings.size())
        return strings[(size_t) v.index];
    return kEmpty;
}

bool File::logical (const Value& v, bool fallback) const noexcept
{
    if (v.kind != Value::Kind::Enum) return fallback;
    const auto& t = text (v);
    if (t == "T" || t == "TRUE") return true;
    if (t == "F" || t == "FALSE") return false;
    return fallback;
}
} // namespace sc::step

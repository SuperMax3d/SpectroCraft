#pragma once
// SpectroCraft - a STEP file (ISO 10303-21, .stp / .step) read into memory: the DATA section's
// entity instances, simple (#12=CIRCLE('',#13,5.);) or complex
// (#14=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));), and their parameters (numbers,
// strings, enumerations, references, lists, typed values such as LENGTH_MEASURE(1.)). No
// geometry here: include/StepReader.h turns the shapes into triangles. No JUCE dependency.
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sc::step
{
/** One parameter. A list's items are contiguous in File::values. */
struct Value
{
    enum class Kind : uint8_t { None, Null, Derived, Integer, Real, String, Enum, Ref, List, Typed, Binary };
    Kind kind = Kind::None;
    uint32_t count = 0;   // List: its items; Typed: the type's keyword id
    int64_t index = 0;    // List: its first item; Typed: its value; String, Enum, Binary: the text; Ref: the entity number
    double number = 0.0;  // Integer, Real

    bool isNumber() const noexcept { return kind == Kind::Real || kind == Kind::Integer; }
    bool isList() const noexcept { return kind == Kind::List; }
    bool isRef() const noexcept { return kind == Kind::Ref; }
};

/** A part of an instance: a type and its own parameters (a simple instance is one part with
    every parameter, its supertypes' first; a complex one holds each type with its own). */
struct Part
{
    uint32_t type = 0;               // keyword id
    uint32_t first = 0, count = 0;   // its parameters in File::values
};

struct Entity
{
    int64_t number = 0;   // #number
    uint32_t firstPart = 0, numParts = 0;
};

class File
{
public:
    static constexpr uint32_t kNoKeyword = 0xffffffffu;

    /** Reads a .stp file's text. False with `error` when it is not one. `progress` (0..1)
        is called now and then; returning false stops (error "Stopped."). An instance that
        cannot be read is skipped and counted (numSkipped). */
    bool parse (std::string_view text, std::string& error, const std::function<bool (double)>& progress = {});

    /** The header: FILE_SCHEMA's first name, FILE_NAME's name and originating system. */
    const std::string& schema() const noexcept { return schema_; }
    const std::string& headerName() const noexcept { return headerName_; }
    const std::string& originatingSystem() const noexcept { return system_; }
    int numSkipped() const noexcept { return skipped_; }

    /** A keyword's id (types and typed values), or kNoKeyword when the file never uses it. */
    uint32_t keyword (std::string_view name) const;
    const std::string& keywordName (uint32_t id) const;

    const Entity* entity (int64_t number) const;
    const Entity* entity (const Value& ref) const { return ref.kind == Value::Kind::Ref ? entity (ref.index) : nullptr; }

    /** The part of type `type` (for a simple instance: itself when it is of that type). */
    const Part* part (const Entity& e, uint32_t type) const noexcept;
    bool isA (const Entity& e, uint32_t type) const noexcept { return part (e, type) != nullptr; }
    /** The first part (a simple instance's only one). */
    const Part& firstPart (const Entity& e) const noexcept { return parts[e.firstPart]; }
    bool isComplex (const Entity& e) const noexcept { return e.numParts > 1; }

    /** A part's parameter i (a None value past its end). */
    const Value& param (const Part& p, size_t i) const noexcept;
    size_t size (const Value& list) const noexcept { return list.kind == Value::Kind::List ? list.count : 0; }
    const Value& item (const Value& list, size_t i) const noexcept;
    /** A number, the number inside a typed value (LENGTH_MEASURE(2.)), else `fallback`. */
    double number (const Value& v, double fallback = 0.0) const noexcept;
    /** A string's or an enumeration's text ("" otherwise); strings decoded to UTF-8. */
    const std::string& text (const Value& v) const noexcept;
    /** .T. / .F. (.U. and anything else: `fallback`). */
    bool logical (const Value& v, bool fallback) const noexcept;

    std::vector<Entity> entities;   // in the file's order
    std::vector<Part> parts;
    std::vector<Value> values;
    std::vector<std::string> strings;

private:
    struct Hash
    {
        using is_transparent = void;
        size_t operator() (std::string_view s) const noexcept { return std::hash<std::string_view> {} (s); }
    };
    uint32_t intern (std::string_view name);

    std::vector<std::string> keywords_;
    std::unordered_map<std::string, uint32_t, Hash, std::equal_to<>> keywordIds_;
    std::unordered_map<int64_t, uint32_t> byNumber_;
    std::string schema_, headerName_, system_;
    int skipped_ = 0;

    friend class Parser;
};

/** A STEP string's text decoded to UTF-8 ('' -> ', \X\hh, \X2\...\X0\, \X4\...\X0\, \S\c). */
std::string decodeString (std::string_view raw);
} // namespace sc::step

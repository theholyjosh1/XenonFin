// json.h - minimal JSON parser for the portable API layer.
//
// Self-contained (no XDK headers, no STL containers): a fixed-capacity node
// pool plus a string arena. That keeps parsing allocation-free at runtime,
// which matters on the console where the worker thread parses inside a fixed
// response buffer.
//
// Supports RFC 8259 objects, arrays, strings (with \" \\ \/ \b \f \n \r \t
// and \uXXXX escapes), numbers, true/false/null. Duplicate keys are kept; the
// accessors return the first match. Depth is capped (kMaxDepth).

#ifndef XENONFIN_API_JSON_H
#define XENONFIN_API_JSON_H

namespace json
{
    const int kMaxNodes       = 8192;
    const int kMaxStringBytes = 65536;
    const int kMaxDepth       = 32;

    enum Type
    {
        TypeNull = 0,
        TypeBool,
        TypeNumber,
        TypeString,
        TypeArray,
        TypeObject
    };

    struct Value
    {
        int    type;
        bool   boolean;
        double number;
        int    keyStart;      // offset of the member name in Document::strings
        int    keyLength;
        int    stringStart;   // offset of the string value
        int    stringLength;
        int    firstChild;    // arrays/objects
        int    lastChild;
        int    nextSibling;
    };

    struct Document
    {
        Value values[kMaxNodes];
        int   valueCount;
        char  strings[kMaxStringBytes];
        int   stringUsed;
        int   root;           // node index or -1
        char  error[64];      // human readable reason on failure
        int   errorOffset;    // byte offset in the input
    };

    // Parses a complete document. Trailing whitespace only; trailing garbage is
    // an error. On failure doc.error says why and false is returned.
    bool Parse(const char* text, int length, Document& doc);

    const Value* Root(const Document& doc);
    const Value* Member(const Document& doc, const Value* object, const char* name);
    const Value* Item(const Document& doc, const Value* array, int index);
    int          Count(const Document& doc, const Value* container);

    // NUL-terminated view of a string value (or of a member name). Returns ""
    // for non-strings so callers can use it directly.
    const char*  String(const Document& doc, const Value* value);

    bool IsType(const Value* value, int type);
}

#endif // XENONFIN_API_JSON_H

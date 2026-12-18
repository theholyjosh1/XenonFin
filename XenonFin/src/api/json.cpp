// json.cpp - minimal JSON parser for the portable API layer.
//
// Fixed-capacity recursive-descent parser. No allocation, no exceptions, no
// STL, so it behaves identically in the desktop unit tests and on the console.

#include "json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace
{
    struct Parser
    {
        const char*      text;
        int              length;
        int              pos;
        json::Document*  doc;

        bool Fail(const char* reason)
        {
            strncpy(doc->error, reason, sizeof(doc->error) - 1);
            doc->error[sizeof(doc->error) - 1] = '\0';
            doc->errorOffset = pos;
            return false;
        }

        void SkipWhitespace()
        {
            while (pos < length)
            {
                const char c = text[pos];
                if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
                    return;
                ++pos;
            }
        }

        int AllocNode(int type)
        {
            if (doc->valueCount >= json::kMaxNodes)
                return -1;

            const int index = doc->valueCount++;
            json::Value& value = doc->values[index];
            memset(&value, 0, sizeof(value));
            value.type = type;
            value.firstChild = -1;
            value.lastChild = -1;
            value.nextSibling = -1;
            return index;
        }

        bool AppendChild(int parent, int child)
        {
            json::Value& p = doc->values[parent];
            if (p.firstChild < 0)
                p.firstChild = child;
            else
                doc->values[p.lastChild].nextSibling = child;
            p.lastChild = child;
            doc->values[child].nextSibling = -1;
            return true;
        }

        bool ReserveString(int bytes)
        {
            if (doc->stringUsed + bytes > json::kMaxStringBytes)
                return Fail("string arena full");
            return true;
        }

        bool PutChar(char c)
        {
            if (!ReserveString(1))
                return false;
            doc->strings[doc->stringUsed++] = c;
            return true;
        }

        bool PutUtf8(unsigned int codepoint)
        {
            if (codepoint < 0x80)
                return PutChar((char)codepoint);

            if (codepoint < 0x800)
            {
                return PutChar((char)(0xC0 | (codepoint >> 6))) &&
                       PutChar((char)(0x80 | (codepoint & 0x3F)));
            }

            if (codepoint < 0x10000)
            {
                return PutChar((char)(0xE0 | (codepoint >> 12))) &&
                       PutChar((char)(0x80 | ((codepoint >> 6) & 0x3F))) &&
                       PutChar((char)(0x80 | (codepoint & 0x3F)));
            }

            return PutChar((char)(0xF0 | (codepoint >> 18))) &&
                   PutChar((char)(0x80 | ((codepoint >> 12) & 0x3F))) &&
                   PutChar((char)(0x80 | ((codepoint >> 6) & 0x3F))) &&
                   PutChar((char)(0x80 | (codepoint & 0x3F)));
        }

        bool ReadHex4(unsigned int& out)
        {
            if (pos + 4 > length)
                return Fail("truncated \\u escape");

            unsigned int value = 0;
            for (int i = 0; i < 4; ++i)
            {
                const char c = text[pos++];
                unsigned int digit;
                if (c >= '0' && c <= '9')      digit = (unsigned int)(c - '0');
                else if (c >= 'a' && c <= 'f') digit = (unsigned int)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') digit = (unsigned int)(c - 'A' + 10);
                else return Fail("bad \\u escape");
                value = (value << 4) | digit;
            }

            out = value;
            return true;
        }

        // Parses a quoted string and appends the decoded bytes to the arena.
        bool ParseStringInto(int& start, int& outLength, bool store)
        {
            if (pos >= length || text[pos] != '"')
                return Fail("expected string");
            ++pos;

            const int begin = store ? doc->stringUsed : 0;

            while (pos < length)
            {
                const unsigned char c = (unsigned char)text[pos++];

                if (c == '"')
                {
                    if (store)
                    {
                        if (!ReserveString(1))
                            return false;
                        doc->strings[doc->stringUsed++] = '\0';
                        start = begin;
                        outLength = doc->stringUsed - begin - 1;
                    }
                    return true;
                }

                if (c == '\\')
                {
                    if (pos >= length)
                        return Fail("truncated escape");

                    const char esc = text[pos++];
                    char decoded = 0;
                    switch (esc)
                    {
                    case '"':  decoded = '"';  break;
                    case '\\': decoded = '\\'; break;
                    case '/':  decoded = '/';  break;
                    case 'b':  decoded = '\b'; break;
                    case 'f':  decoded = '\f'; break;
                    case 'n':  decoded = '\n'; break;
                    case 'r':  decoded = '\r'; break;
                    case 't':  decoded = '\t'; break;
                    case 'u':
                    {
                        unsigned int code = 0;
                        if (!ReadHex4(code))
                            return false;

                        if (code >= 0xD800 && code <= 0xDBFF &&
                            pos + 6 <= length && text[pos] == '\\' &&
                            text[pos + 1] == 'u')
                        {
                            const int save = pos;
                            pos += 2;
                            unsigned int low = 0;
                            if (ReadHex4(low) && low >= 0xDC00 && low <= 0xDFFF)
                                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                            else
                                pos = save;
                        }

                        if (code >= 0xD800 && code <= 0xDFFF)
                            code = '?'; // unpaired surrogate

                        if (store && !PutUtf8(code))
                            return false;
                        continue;
                    }
                    default:
                        return Fail("bad escape");
                    }

                    if (store && !PutChar(decoded))
                        return false;
                    continue;
                }

                if (c < 0x20)
                    return Fail("control character in string");

                if (store && !PutChar((char)c))
                    return false;
            }

            return Fail("unterminated string");
        }

        bool ParseNumber(double& out)
        {
            const int begin = pos;

            if (pos < length && text[pos] == '-')
                ++pos;

            const int digitsBegin = pos;
            while (pos < length && text[pos] >= '0' && text[pos] <= '9')
                ++pos;
            if (pos == digitsBegin)
                return Fail("bad number");

            if (pos < length && text[pos] == '.')
            {
                ++pos;
                const int fractionBegin = pos;
                while (pos < length && text[pos] >= '0' && text[pos] <= '9')
                    ++pos;
                if (pos == fractionBegin)
                    return Fail("bad number");
            }

            if (pos < length && (text[pos] == 'e' || text[pos] == 'E'))
            {
                ++pos;
                if (pos < length && (text[pos] == '+' || text[pos] == '-'))
                    ++pos;
                const int exponentBegin = pos;
                while (pos < length && text[pos] >= '0' && text[pos] <= '9')
                    ++pos;
                if (pos == exponentBegin)
                    return Fail("bad number");
            }

            const int tokenLength = pos - begin;
            if (tokenLength >= 64)
                return Fail("number too long");

            char buffer[64];
            memcpy(buffer, text + begin, (size_t)tokenLength);
            buffer[tokenLength] = '\0';
            out = strtod(buffer, NULL);
            return true;
        }

        bool ParseValue(int& index, int depth)
        {
            if (depth > json::kMaxDepth)
                return Fail("too deeply nested");

            SkipWhitespace();
            if (pos >= length)
                return Fail("unexpected end of input");

            const char c = text[pos];

            if (c == '{')
            {
                ++pos;
                const int node = AllocNode(json::TypeObject);
                if (node < 0)
                    return Fail("too many values");

                SkipWhitespace();
                if (pos < length && text[pos] == '}')
                {
                    ++pos;
                    index = node;
                    return true;
                }

                for (;;)
                {
                    SkipWhitespace();

                    int keyStart = 0;
                    int keyLength = 0;
                    if (!ParseStringInto(keyStart, keyLength, true))
                        return false;

                    SkipWhitespace();
                    if (pos >= length || text[pos] != ':')
                        return Fail("expected ':'");
                    ++pos;

                    int child = -1;
                    if (!ParseValue(child, depth + 1))
                        return false;

                    doc->values[child].keyStart = keyStart;
                    doc->values[child].keyLength = keyLength;
                    AppendChild(node, child);

                    SkipWhitespace();
                    if (pos < length && text[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    if (pos < length && text[pos] == '}')
                    {
                        ++pos;
                        index = node;
                        return true;
                    }
                    return Fail("expected ',' or '}'");
                }
            }

            if (c == '[')
            {
                ++pos;
                const int node = AllocNode(json::TypeArray);
                if (node < 0)
                    return Fail("too many values");

                SkipWhitespace();
                if (pos < length && text[pos] == ']')
                {
                    ++pos;
                    index = node;
                    return true;
                }

                for (;;)
                {
                    int child = -1;
                    if (!ParseValue(child, depth + 1))
                        return false;
                    AppendChild(node, child);

                    SkipWhitespace();
                    if (pos < length && text[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    if (pos < length && text[pos] == ']')
                    {
                        ++pos;
                        index = node;
                        return true;
                    }
                    return Fail("expected ',' or ']'");
                }
            }

            if (c == '"')
            {
                const int node = AllocNode(json::TypeString);
                if (node < 0)
                    return Fail("too many values");

                int start = 0;
                int stringLength = 0;
                if (!ParseStringInto(start, stringLength, true))
                    return false;

                doc->values[node].stringStart = start;
                doc->values[node].stringLength = stringLength;
                index = node;
                return true;
            }

            if (c == 't')
            {
                if (length - pos >= 4 && memcmp(text + pos, "true", 4) == 0)
                {
                    pos += 4;
                    const int node = AllocNode(json::TypeBool);
                    if (node < 0)
                        return Fail("too many values");
                    doc->values[node].boolean = true;
                    index = node;
                    return true;
                }
                return Fail("bad literal");
            }

            if (c == 'f')
            {
                if (length - pos >= 5 && memcmp(text + pos, "false", 5) == 0)
                {
                    pos += 5;
                    const int node = AllocNode(json::TypeBool);
                    if (node < 0)
                        return Fail("too many values");
                    doc->values[node].boolean = false;
                    index = node;
                    return true;
                }
                return Fail("bad literal");
            }

            if (c == 'n')
            {
                if (length - pos >= 4 && memcmp(text + pos, "null", 4) == 0)
                {
                    pos += 4;
                    const int node = AllocNode(json::TypeNull);
                    if (node < 0)
                        return Fail("too many values");
                    index = node;
                    return true;
                }
                return Fail("bad literal");
            }

            if (c == '-' || (c >= '0' && c <= '9'))
            {
                const int node = AllocNode(json::TypeNumber);
                if (node < 0)
                    return Fail("too many values");

                double number = 0.0;
                if (!ParseNumber(number))
                    return false;

                doc->values[node].number = number;
                index = node;
                return true;
            }

            return Fail("unexpected character");
        }
    };
}

namespace json
{
    bool Parse(const char* text, int length, Document& doc)
    {
        doc.valueCount = 0;
        doc.stringUsed = 0;
        doc.root = -1;
        doc.error[0] = '\0';
        doc.errorOffset = 0;

        if (text == 0 || length <= 0)
        {
            strncpy(doc.error, "empty document", sizeof(doc.error) - 1);
            doc.error[sizeof(doc.error) - 1] = '\0';
            return false;
        }

        Parser parser;
        parser.text = text;
        parser.length = length;
        parser.pos = 0;
        parser.doc = &doc;

        int root = -1;
        if (!parser.ParseValue(root, 0))
            return false;

        parser.SkipWhitespace();
        if (parser.pos != length)
            return parser.Fail("trailing characters");

        doc.root = root;
        return true;
    }

    const Value* Root(const Document& doc)
    {
        if (doc.root < 0 || doc.root >= doc.valueCount)
            return 0;
        return &doc.values[doc.root];
    }

    int Count(const Document& doc, const Value* container)
    {
        if (container == 0)
            return 0;
        if (container->type != TypeArray && container->type != TypeObject)
            return 0;

        int count = 0;
        for (int i = container->firstChild; i >= 0 && i < doc.valueCount;
             i = doc.values[i].nextSibling)
            ++count;
        return count;
    }

    const Value* Item(const Document& doc, const Value* array, int index)
    {
        if (array == 0 || index < 0)
            return 0;

        int i = array->firstChild;
        while (i >= 0 && i < doc.valueCount)
        {
            if (index == 0)
                return &doc.values[i];
            --index;
            i = doc.values[i].nextSibling;
        }
        return 0;
    }

    const Value* Member(const Document& doc, const Value* object, const char* name)
    {
        if (object == 0 || name == 0 || object->type != TypeObject)
            return 0;

        const size_t nameLength = strlen(name);

        for (int i = object->firstChild; i >= 0 && i < doc.valueCount;
             i = doc.values[i].nextSibling)
        {
            const Value& child = doc.values[i];
            if ((size_t)child.keyLength != nameLength)
                continue;
            if (child.keyStart < 0 || child.keyStart + child.keyLength > kMaxStringBytes)
                continue;
            if (strncmp(doc.strings + child.keyStart, name, nameLength) == 0)
                return &child;
        }
        return 0;
    }

    const char* String(const Document& doc, const Value* value)
    {
        if (value == 0 || value->type != TypeString)
            return "";
        if (value->stringStart < 0 ||
            value->stringStart + value->stringLength >= kMaxStringBytes)
            return "";
        return doc.strings + value->stringStart;
    }

    bool IsType(const Value* value, int type)
    {
        return value != 0 && value->type == type;
    }
}

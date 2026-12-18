// net_address.cpp - portable IPv4 address / sockaddr_in encoding.

#include "net_address.h"

#include <stdio.h>
#include <string.h>

namespace
{
    bool IsDigit(char c)
    {
        return c >= '0' && c <= '9';
    }
}

namespace net_address
{
    bool ParseIPv4(const char* text, unsigned char out[kIPv4Bytes])
    {
        if (text == 0 || text[0] == '\0')
            return false;

        const char* p = text;
        for (int part = 0; part < kIPv4Bytes; ++part)
        {
            if (!IsDigit(*p))
                return false;

            int value = 0;
            int digits = 0;
            while (IsDigit(*p))
            {
                value = value * 10 + (*p - '0');
                if (value > 255)
                    return false;
                ++digits;
                if (digits > 3)
                    return false;
                ++p;
            }

            out[part] = (unsigned char)value;

            if (part < kIPv4Bytes - 1)
            {
                if (*p != '.')
                    return false;
                ++p;
            }
        }

        return *p == '\0';
    }

    void FormatIPv4(const unsigned char address[kIPv4Bytes],
                    char* out, int outSize)
    {
        if (out == 0 || outSize <= 0)
            return;

        if (address == 0)
        {
            out[0] = '\0';
            return;
        }

        _snprintf(out, (size_t)outSize - 1, "%u.%u.%u.%u",
                  (unsigned int)address[0], (unsigned int)address[1],
                  (unsigned int)address[2], (unsigned int)address[3]);
        out[outSize - 1] = '\0';
    }

    bool BuildIPv4Bytes(const unsigned char address[kIPv4Bytes], int port,
                        bool bigEndianHost, unsigned char out[kSockaddrBytes])
    {
        if (address == 0 || out == 0)
            return false;
        if (port < 1 || port > 65535)
            return false;

        memset(out, 0, kSockaddrBytes);

        // AF_INET == 2 in host byte order. On the big-endian Xbox 360 the
        // first two bytes are 00 02; on a little-endian PC they are 02 00.
        if (bigEndianHost)
        {
            out[0] = 0;
            out[1] = 2;
        }
        else
        {
            out[0] = 2;
            out[1] = 0;
        }

        // sin_port is always network byte order.
        out[2] = (unsigned char)((port >> 8) & 0xFF);
        out[3] = (unsigned char)(port & 0xFF);

        memcpy(out + 4, address, kIPv4Bytes);
        return true;
    }

    bool BuildIPv4(const char* host, int port, bool bigEndianHost,
                   unsigned char out[kSockaddrBytes])
    {
        unsigned char address[kIPv4Bytes];
        if (!ParseIPv4(host, address))
            return false;
        return BuildIPv4Bytes(address, port, bigEndianHost, out);
    }

    bool HostIsBigEndian()
    {
        const unsigned short probe = 0x0102;
        return *(const unsigned char*)&probe == 0x01;
    }
}

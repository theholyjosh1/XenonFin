// net_address.h - portable IPv4 address / sockaddr_in encoding.
//
// The Xbox 360 is big-endian PowerPC. This module makes the byte order
// explicit instead of relying on the host's inet_addr/htons behaviour:
//
//   sin_family is in HOST byte order (AF_INET = 2)
//   sin_port   is in NETWORK byte order (big-endian)
//   sin_addr   is four address bytes in NETWORK byte order
//
// BuildIPv4() writes the complete 16-byte sockaddr_in image, so the caller
// can memcpy it into a real sockaddr_in on any target. The desktop tests call
// it with bigEndianHost=true to reproduce the console ABI exactly.
//
// XDK-free so it can be compiled and tested on the PC.

#ifndef XENONFIN_API_NET_ADDRESS_H
#define XENONFIN_API_NET_ADDRESS_H

namespace net_address
{
    const int kIPv4Bytes     = 4;
    const int kSockaddrBytes = 16;

    // Strict dotted-quad parser: four decimal parts, each 0-255.
    // "1.2.3" (short form) and "1.2.3.4.5" are rejected.
    bool ParseIPv4(const char* text, unsigned char out[kIPv4Bytes]);

    // Formats four network-order bytes as "a.b.c.d".
    void FormatIPv4(const unsigned char address[kIPv4Bytes],
                    char* out, int outSize);

    // Fills a sockaddr_in image from four network-order address bytes.
    // bigEndianHost selects the byte order used for sin_family only.
    bool BuildIPv4Bytes(const unsigned char address[kIPv4Bytes], int port,
                        bool bigEndianHost, unsigned char out[kSockaddrBytes]);

    // Convenience: parses host and then calls BuildIPv4Bytes.
    bool BuildIPv4(const char* host, int port, bool bigEndianHost,
                   unsigned char out[kSockaddrBytes]);

    // True when this process is running on a big-endian CPU (Xbox 360).
    bool HostIsBigEndian();
}

#endif // XENONFIN_API_NET_ADDRESS_H

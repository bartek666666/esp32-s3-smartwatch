#include <stdio.h>
#include <string.h>
#include "lan_names.h"
#include "lwip/sockets.h"

#define MDNS_IP     0xE00000FBu     /* 224.0.0.251 */

/* DNS query for <d.c.b.a>.in-addr.arpa PTR; qu = mDNS "unicast response" bit */
static int build_query(uint8_t *q, uint32_t ip, uint16_t id, bool qu)
{
    int n = 0;
    q[n++] = id >> 8;
    q[n++] = id;
    q[n++] = qu ? 0x00 : 0x01;          /* RD only for the unicast DNS server */
    q[n++] = 0;
    q[n++] = 0; q[n++] = 1;             /* QDCOUNT */
    memset(q + n, 0, 6);
    n += 6;
    for (int i = 0; i < 4; i++) {
        char label[4];
        const int l = snprintf(label, sizeof(label), "%lu", (unsigned long)((ip >> (8 * i)) & 0xFF));
        q[n++] = l;
        memcpy(q + n, label, l);
        n += l;
    }
    q[n++] = 7;
    memcpy(q + n, "in-addr", 7);
    n += 7;
    q[n++] = 4;
    memcpy(q + n, "arpa", 4);
    n += 4;
    q[n++] = 0;
    q[n++] = 0; q[n++] = 12;            /* PTR */
    q[n++] = qu ? 0x80 : 0x00;          /* class IN (+QU) */
    q[n++] = 1;
    return n;
}

/* Reads a (possibly compressed) domain name at off; returns the offset after it, -1 on error */
static int read_name(const uint8_t *m, int len, int off, char *out, size_t size, int depth)
{
    size_t o = strlen(out);
    while (off < len && depth < 8) {
        const uint8_t l = m[off];
        if (l == 0) {
            return off + 1;
        }
        if ((l & 0xC0) == 0xC0) {
            if (off + 1 >= len) {
                return -1;
            }
            read_name(m, len, ((l & 0x3F) << 8) | m[off + 1], out, size, depth + 1);
            return off + 2;
        }
        if (off + 1 + l > len) {
            return -1;
        }
        if (o + l + 2 < size) {
            if (o) {
                out[o++] = '.';
            }
            memcpy(out + o, m + off + 1, l);
            o += l;
            out[o] = '\0';
        }
        off += 1 + l;
    }
    return -1;
}

/* First PTR answer of a response; strips ".local" / the search domain */
static bool parse_answer(const uint8_t *m, int len, char *out, size_t size)
{
    if (len < 12 || !(m[2] & 0x80)) {
        return false;
    }
    const int qd = m[4] << 8 | m[5], an = m[6] << 8 | m[7];
    int off = 12;
    char skip[128];
    for (int i = 0; i < qd && off > 0; i++) {
        skip[0] = '\0';
        off = read_name(m, len, off, skip, sizeof(skip), 0);
        off += 4;
    }
    for (int i = 0; i < an && off > 0 && off < len; i++) {
        skip[0] = '\0';
        off = read_name(m, len, off, skip, sizeof(skip), 0);
        if (off < 0 || off + 10 > len) {
            return false;
        }
        const int type = m[off] << 8 | m[off + 1];
        const int rdlen = m[off + 8] << 8 | m[off + 9];
        off += 10;
        if (type == 12 && off + rdlen <= len) {
            out[0] = '\0';
            read_name(m, len, off, out, size, 0);
            char *dot = strchr(out, '.');
            if (dot) {
                *dot = '\0';           /* host name only */
            }
            return out[0] != '\0';
        }
        off += rdlen;
    }
    return false;
}

bool lan_reverse_name(uint32_t ip, uint32_t dns_ip, char *out, size_t size, int timeout_ms)
{
    out[0] = '\0';
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) {
        return false;
    }
    uint8_t q[64], r[512];
    static uint16_t id = 0x2012;
    id++;
    struct sockaddr_in to = {.sin_family = AF_INET};
    if (dns_ip) {
        to.sin_port = htons(53);
        to.sin_addr.s_addr = htonl(dns_ip);
        const int n = build_query(q, ip, id, false);
        sendto(s, q, n, 0, (struct sockaddr *)&to, sizeof(to));
    }
    to.sin_port = htons(5353);
    to.sin_addr.s_addr = htonl(MDNS_IP);
    const int n = build_query(q, ip, id, true);
    sendto(s, q, n, 0, (struct sockaddr *)&to, sizeof(to));

    bool found = false;
    struct timeval tv = {.tv_sec = 0, .tv_usec = timeout_ms * 1000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    for (int tries = 0; tries < 3 && !found; tries++) {
        const int len = recv(s, r, sizeof(r), 0);
        if (len <= 0) {
            break;
        }
        found = parse_answer(r, len, out, size);
    }
    close(s);
    return found;
}

/*
 * MatrixOS networking
 *
 * A small internet stack on top of the network card driver:
 *
 *   Ethernet   frames to and from the card
 *   ARP        finding the hardware address for an IP address
 *   IPv4       addressing, checksums (no fragments)
 *   ICMP       answering pings, and "ping" for the Terminal
 *   UDP        for DHCP and DNS
 *   DHCP       getting an address automatically when MatrixOS starts
 *   DNS        turning "example.com" into an IP address
 *   TCP        reliable connections (client side): sequence numbers,
 *              acknowledgements, resending what's lost
 *   TLS 1.3    encryption for https:// (tls.c, crypto.c)
 *   HTTP       fetching web pages, plain or secure
 *
 * Everything runs from net_poll(), called whenever MatrixOS waits for
 * something, so the system never stops while waiting for the network.
 */
#include "../include/tls.h"

/* ---------- byte order and checksums ---------- */

static unsigned short htons(unsigned short v) { return (unsigned short)((v >> 8) | (v << 8)); }
static unsigned int htonl(unsigned int v)
{
    return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000) | (v << 24);
}
#define ntohs htons
#define ntohl htonl

static unsigned int sum_words(const void *data, int length, unsigned int sum)
{
    const unsigned char *p = data;

    while (length > 1)
    {
        sum += (unsigned int)(p[0] << 8 | p[1]);
        p += 2;
        length -= 2;
    }

    if (length)
        sum += (unsigned int)(p[0] << 8);

    return sum;
}

static unsigned short fold(unsigned int sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFF) + (sum >> 16);
    return htons((unsigned short)~sum);
}

static void copy(void *dst, const void *src, int n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n-- > 0)
        *d++ = *s++;
}

static int same(const void *a, const void *b, int n)
{
    const unsigned char *x = a, *y = b;
    while (n-- > 0)
        if (*x++ != *y++)
            return 0;
    return 1;
}

static int slen(const char *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

static void scopy(char *dst, const char *src, int max)
{
    int i = 0;
    while (src[i] && i < max - 1)
    {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}


/* ---------- state ---------- */

static unsigned char my_mac[6];
static unsigned int my_ip, gateway, netmask, dns_server;    /* host byte order */
static int configured = 0;
static int ready = 0;

static const unsigned char broadcast_mac[6] = { 255, 255, 255, 255, 255, 255 };

static unsigned int now(void) { return timer_ticks(); }

/* Today, for checking certificates' dates: YYYYMMDDHHMMSS. */
void tls_now(char out[16])
{
    int y, mo, d, h, mi, se;
    rtc_read_date(&y, &mo, &d);
    rtc_read(&h, &mi, &se);
    int v[6] = { y, mo, d, h, mi, se };
    int o = 0;
    for (int i = 0; i < 6; i++)
    {
        int digits = i == 0 ? 4 : 2, x = v[i];
        for (int k = digits - 1; k >= 0; k--)
        {
            out[o + k] = (char)('0' + x % 10);
            x /= 10;
        }
        o += digits;
    }
    out[o] = 0;
}

/* The roots MatrixOS trusts (assets/roots.bin), kept on the disk after the apps. */
#define ROOTS_SECTOR  15360
#define ROOTS_SECTORS 256

static void load_roots(void)
{
    unsigned char *buf = kmalloc(ROOTS_SECTORS * 512);

    if (!buf)
        return;
    if (!ata_read(ROOTS_SECTOR, ROOTS_SECTORS, buf) || buf[0] != 'M' || buf[1] != 'X' ||
        buf[2] != 'C' || buf[3] != 'A')
    {
        kfree(buf);
        return;
    }
    pki_set_roots(buf, ROOTS_SECTORS * 512);
}

/* Random bytes for encryption keys: SHA-256 over a counter, the CPU's
   cycle counter, the time, and whatever came before. */
void tls_random(unsigned char *out, int length)
{
    static unsigned char pool[32];
    static unsigned int counter = 0;

    while (length > 0)
    {
        struct sha256_context ctx;
        unsigned int lo, hi, mix[4];

        __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        mix[0] = lo;
        mix[1] = hi;
        mix[2] = timer_ticks();
        mix[3] = ++counter;

        sha256_init(&ctx);
        sha256_update(&ctx, pool, 32);
        sha256_update(&ctx, mix, sizeof(mix));
        sha256_final(&ctx, pool);

        sha256_init(&ctx);
        sha256_update(&ctx, pool, 32);
        sha256_update(&ctx, "out", 3);
        unsigned char block[32];
        sha256_final(&ctx, block);

        int n = length < 32 ? length : 32;
        copy(out, block, n);
        out += n;
        length -= n;
    }
}

static unsigned int random_state = 0x1234567;
static unsigned int net_random(void)
{
    random_state = random_state * 1103515245u + 12345u + now();
    return random_state >> 8;
}


/* ---------- Ethernet ---------- */

#define ETH_IP  0x0800
#define ETH_ARP 0x0806

static unsigned char frame[1600];

static void eth_send(const unsigned char *dst, unsigned short type, const void *payload, int length)
{
    copy(frame, dst, 6);
    copy(frame + 6, my_mac, 6);
    frame[12] = (unsigned char)(type >> 8);
    frame[13] = (unsigned char)type;
    copy(frame + 14, payload, length);
    nic_send(frame, 14 + length);
}


/* ---------- ARP ---------- */

struct arp_packet
{
    unsigned short htype, ptype;
    unsigned char hlen, plen;
    unsigned short op;
    unsigned char sha[6];
    unsigned int spa;
    unsigned char tha[6];
    unsigned int tpa;
} __attribute__((packed));

#define ARP_CACHE 16

static struct { unsigned int ip; unsigned char mac[6]; } arp_cache[ARP_CACHE];
static int arp_used = 0;

/* One packet waits for its ARP answer, then goes out. */
static unsigned char waiting_packet[1500];
static int waiting_length = 0;
static unsigned int waiting_ip = 0;

static void arp_remember(unsigned int ip, const unsigned char *mac)
{
    for (int i = 0; i < arp_used; i++)
        if (arp_cache[i].ip == ip)
        {
            copy(arp_cache[i].mac, mac, 6);
            return;
        }

    int slot = arp_used < ARP_CACHE ? arp_used++ : (int)(net_random() % ARP_CACHE);
    arp_cache[slot].ip = ip;
    copy(arp_cache[slot].mac, mac, 6);
}

static const unsigned char *arp_lookup(unsigned int ip)
{
    for (int i = 0; i < arp_used; i++)
        if (arp_cache[i].ip == ip)
            return arp_cache[i].mac;
    return 0;
}

static void arp_send(unsigned short op, const unsigned char *tha, unsigned int tpa)
{
    struct arp_packet a;

    a.htype = htons(1);
    a.ptype = htons(ETH_IP);
    a.hlen = 6;
    a.plen = 4;
    a.op = htons(op);
    copy(a.sha, my_mac, 6);
    a.spa = htonl(my_ip);
    copy(a.tha, tha, 6);
    a.tpa = htonl(tpa);

    eth_send(op == 1 ? broadcast_mac : tha, ETH_ARP, &a, sizeof(a));
}

static void eth_send_ip(unsigned int ip, const void *packet, int length);

static void arp_receive(const unsigned char *data, int length)
{
    if (length < (int)sizeof(struct arp_packet))
        return;

    struct arp_packet a;
    copy(&a, data, sizeof(a));

    unsigned int spa = ntohl(a.spa), tpa = ntohl(a.tpa);

    if (spa)
        arp_remember(spa, a.sha);

    if (ntohs(a.op) == 1 && configured && tpa == my_ip)
        arp_send(2, a.sha, spa);

    /* The answer we were waiting for? Send the held packet. */
    if (waiting_length && spa == waiting_ip)
    {
        int n = waiting_length;
        waiting_length = 0;
        eth_send_ip(spa, waiting_packet, n);
    }
}

/* Send an IP packet to the next hop (the gateway, if it's not local). */
static void eth_send_ip(unsigned int dest, const void *packet, int length)
{
    unsigned int hop = dest;

    if (dest == 0xFFFFFFFF || !configured)
    {
        eth_send(broadcast_mac, ETH_IP, packet, length);
        return;
    }

    if ((dest & netmask) != (my_ip & netmask))
        hop = gateway;

    const unsigned char *mac = arp_lookup(hop);

    if (mac)
    {
        eth_send(mac, ETH_IP, packet, length);
        return;
    }

    /* Ask who has it; send the packet when the answer comes. */
    if (length <= (int)sizeof(waiting_packet))
    {
        copy(waiting_packet, packet, length);
        waiting_length = length;
        waiting_ip = hop;
    }

    arp_send(1, broadcast_mac, hop);
}


/* ---------- IPv4 ---------- */

#define PROTO_ICMP 1
#define PROTO_TCP  6
#define PROTO_UDP  17

struct ip_header
{
    unsigned char ver_ihl, tos;
    unsigned short length, id, frag;
    unsigned char ttl, proto;
    unsigned short checksum;
    unsigned int src, dst;
} __attribute__((packed));

static unsigned short ip_id = 1;
static unsigned char packet[1600];

static void ip_send(unsigned int dest, int proto, const void *payload, int length)
{
    struct ip_header *h = (struct ip_header *)packet;

    if (length > 1480)
        return;

    h->ver_ihl = 0x45;
    h->tos = 0;
    h->length = htons((unsigned short)(20 + length));
    h->id = htons(ip_id++);
    h->frag = htons(0x4000);                    /* don't fragment */
    h->ttl = 64;
    h->proto = (unsigned char)proto;
    h->checksum = 0;
    h->src = htonl(configured ? my_ip : 0);
    h->dst = htonl(dest);
    h->checksum = fold(sum_words(h, 20, 0));

    copy(packet + 20, payload, length);
    eth_send_ip(dest, packet, 20 + length);
}

/* Checksum over the TCP/UDP "pseudo header" plus the segment. */
static unsigned short transport_checksum(unsigned int src, unsigned int dst, int proto,
                                         const void *data, int length)
{
    unsigned int sum = 0;

    sum += src >> 16;
    sum += src & 0xFFFF;
    sum += dst >> 16;
    sum += dst & 0xFFFF;
    sum += (unsigned int)proto;
    sum += (unsigned int)length;
    return fold(sum_words(data, length, sum));
}


/* ---------- ICMP (ping) ---------- */

static volatile int ping_waiting = 0;
static volatile unsigned int ping_sent_at, ping_reply_ticks;
static unsigned short ping_seq = 0;

static void icmp_receive(unsigned int src, const unsigned char *data, int length)
{
    if (length < 8)
        return;

    if (data[0] == 8)
    {
        /* Echo request: answer it. */
        unsigned char reply[1480];

        if (length > (int)sizeof(reply))
            return;

        copy(reply, data, length);
        reply[0] = 0;
        reply[2] = reply[3] = 0;
        unsigned short c = fold(sum_words(reply, length, 0));
        copy(reply + 2, &c, 2);
        ip_send(src, PROTO_ICMP, reply, length);
    }
    else if (data[0] == 0 && ping_waiting && (data[6] << 8 | data[7]) == ping_seq)
    {
        ping_reply_ticks = now() - ping_sent_at;
        ping_waiting = 0;
    }
}

/* Ping an address; returns the round trip in ticks, or -1. Waits up to 2s. */
int net_ping(unsigned int ip)
{
    unsigned char echo[40];

    if (!configured)
        return -1;

    for (int i = 0; i < 40; i++)
        echo[i] = (unsigned char)('a' + i % 26);

    echo[0] = 8;
    echo[1] = 0;
    echo[2] = echo[3] = 0;
    echo[4] = 0x4D;
    echo[5] = 0x58;
    ping_seq++;
    echo[6] = (unsigned char)(ping_seq >> 8);
    echo[7] = (unsigned char)ping_seq;

    unsigned short c = fold(sum_words(echo, sizeof(echo), 0));
    copy(echo + 2, &c, 2);

    ping_waiting = 1;
    ping_sent_at = now();
    ip_send(ip, PROTO_ICMP, echo, sizeof(echo));

    while (ping_waiting && now() - ping_sent_at < TIMER_HZ * 2)
    {
        net_poll();
        cpu_idle();
    }

    if (ping_waiting)
    {
        ping_waiting = 0;
        return -1;
    }

    return (int)ping_reply_ticks;
}


/* ---------- UDP ---------- */

struct udp_header
{
    unsigned short src_port, dst_port, length, checksum;
} __attribute__((packed));

static void udp_send(unsigned int dest, unsigned short src_port, unsigned short dst_port,
                     const void *data, int length)
{
    unsigned char seg[1480];
    struct udp_header *u = (struct udp_header *)seg;

    if (length > (int)sizeof(seg) - 8)
        return;

    u->src_port = htons(src_port);
    u->dst_port = htons(dst_port);
    u->length = htons((unsigned short)(8 + length));
    u->checksum = 0;
    copy(seg + 8, data, length);
    u->checksum = transport_checksum(configured ? my_ip : 0, dest, PROTO_UDP, seg, 8 + length);
    if (!u->checksum)
        u->checksum = 0xFFFF;

    ip_send(dest, PROTO_UDP, seg, 8 + length);
}

static void dhcp_receive(const unsigned char *data, int length);
static void dns_receive(const unsigned char *data, int length);

#define DHCP_CLIENT 68
#define DHCP_SERVER 67
#define DNS_PORT    53
#define DNS_LOCAL   53531

static void udp_receive(const unsigned char *data, int length)
{
    if (length < 8)
        return;

    int port = data[2] << 8 | data[3];
    int ulen = data[4] << 8 | data[5];

    if (ulen < 8 || ulen > length)
        return;

    if (port == DHCP_CLIENT)
        dhcp_receive(data + 8, ulen - 8);
    else if (port == DNS_LOCAL)
        dns_receive(data + 8, ulen - 8);
}


/* ---------- DHCP ---------- */

enum { DHCP_OFF, DHCP_DISCOVERING, DHCP_REQUESTING, DHCP_BOUND };

static int dhcp_state = DHCP_OFF;
static unsigned int dhcp_xid, dhcp_offer, dhcp_server_id, dhcp_sent_at;
static int dhcp_tries = 0;

static void dhcp_send(int type)
{
    unsigned char m[300];

    for (int i = 0; i < (int)sizeof(m); i++)
        m[i] = 0;

    m[0] = 1;                       /* request */
    m[1] = 1;                       /* Ethernet */
    m[2] = 6;
    unsigned int x = htonl(dhcp_xid);
    copy(m + 4, &x, 4);
    m[10] = 0x80;                   /* please broadcast the answer */
    copy(m + 28, my_mac, 6);
    m[236] = 99; m[237] = 130; m[238] = 83; m[239] = 99;     /* magic cookie */

    int o = 240;
    m[o++] = 53; m[o++] = 1; m[o++] = (unsigned char)type;
    m[o++] = 55; m[o++] = 3; m[o++] = 1; m[o++] = 3; m[o++] = 6;   /* want mask, router, DNS */

    if (type == 3)
    {
        unsigned int ip = htonl(dhcp_offer), sid = htonl(dhcp_server_id);
        m[o++] = 50; m[o++] = 4; copy(m + o, &ip, 4); o += 4;
        m[o++] = 54; m[o++] = 4; copy(m + o, &sid, 4); o += 4;
    }

    m[o++] = 12; m[o++] = 8; copy(m + o, "matrixos", 8); o += 8;   /* host name */
    m[o++] = 255;

    udp_send(0xFFFFFFFF, DHCP_CLIENT, DHCP_SERVER, m, o < 300 ? 300 : o);
    dhcp_sent_at = now();
}

static void dhcp_start(void)
{
    dhcp_xid = net_random();
    dhcp_state = DHCP_DISCOVERING;
    dhcp_tries++;
    dhcp_send(1);
}

static void dhcp_receive(const unsigned char *m, int length)
{
    if (length < 240 || m[0] != 2)
        return;

    unsigned int xid = (unsigned int)(m[4] << 24 | m[5] << 16 | m[6] << 8 | m[7]);

    if (xid != dhcp_xid || m[236] != 99 || m[239] != 99)
        return;

    unsigned int yiaddr = (unsigned int)(m[16] << 24 | m[17] << 16 | m[18] << 8 | m[19]);
    int type = 0;
    unsigned int mask = 0xFFFFFF00, router = 0, dns = 0, server = 0;

    for (int o = 240; o < length && m[o] != 255;)
    {
        int code = m[o];

        if (code == 0)
        {
            o++;
            continue;
        }

        if (o + 1 >= length)
            break;

        int n = m[o + 1];
        const unsigned char *v = m + o + 2;

        if (o + 2 + n > length)
            break;

        unsigned int word = n >= 4 ? (unsigned int)(v[0] << 24 | v[1] << 16 | v[2] << 8 | v[3]) : 0;

        if (code == 53 && n >= 1) type = v[0];
        if (code == 1 && n >= 4) mask = word;
        if (code == 3 && n >= 4) router = word;
        if (code == 6 && n >= 4) dns = word;
        if (code == 54 && n >= 4) server = word;

        o += 2 + n;
    }

    if (type == 2 && dhcp_state == DHCP_DISCOVERING)
    {
        dhcp_offer = yiaddr;
        dhcp_server_id = server;
        dhcp_state = DHCP_REQUESTING;
        dhcp_send(3);
    }
    else if (type == 5 && dhcp_state == DHCP_REQUESTING)
    {
        my_ip = yiaddr;
        netmask = mask;
        gateway = router;
        dns_server = dns ? dns : router;
        configured = 1;
        dhcp_state = DHCP_BOUND;
    }
    else if (type == 6)
        dhcp_state = DHCP_OFF;          /* refused: start again */
}


/* ---------- DNS ---------- */

#define DNS_CACHE 8

static struct { char name[64]; unsigned int ip; } dns_cache[DNS_CACHE];
static int dns_cache_next = 0;

static char dns_name[128];
static unsigned short dns_id;
static int dns_state = 0;               /* 0 idle, 1 waiting, 2 done, 3 failed */
static unsigned int dns_answer, dns_sent_at;
static int dns_tries;

static int dns_cached(const char *name, unsigned int *ip)
{
    for (int i = 0; i < DNS_CACHE; i++)
    {
        if (dns_cache[i].name[0] && slen(dns_cache[i].name) == slen(name) &&
            same(dns_cache[i].name, name, slen(name)))
        {
            *ip = dns_cache[i].ip;
            return 1;
        }
    }
    return 0;
}

static void dns_send(void)
{
    unsigned char q[300];
    int o = 12;

    for (int i = 0; i < 12; i++)
        q[i] = 0;

    q[0] = (unsigned char)(dns_id >> 8);
    q[1] = (unsigned char)dns_id;
    q[2] = 0x01;                        /* recursion please */
    q[5] = 1;                           /* one question */

    /* "www.example.com" -> 3www7example3com0 */
    const char *p = dns_name;

    while (*p && o < 280)
    {
        int n = 0;
        while (p[n] && p[n] != '.')
            n++;
        if (n > 63)
            n = 63;
        q[o++] = (unsigned char)n;
        copy(q + o, p, n);
        o += n;
        p += n;
        if (*p == '.')
            p++;
    }

    q[o++] = 0;
    q[o++] = 0; q[o++] = 1;             /* type A */
    q[o++] = 0; q[o++] = 1;             /* class IN */

    udp_send(dns_server, DNS_LOCAL, DNS_PORT, q, o);
    dns_sent_at = now();
}

static int skip_name(const unsigned char *m, int length, int o)
{
    while (o < length)
    {
        if (m[o] == 0)
            return o + 1;
        if ((m[o] & 0xC0) == 0xC0)
            return o + 2;
        o += m[o] + 1;
    }
    return length;
}

static void dns_receive(const unsigned char *m, int length)
{
    if (dns_state != 1 || length < 12 || (m[0] << 8 | m[1]) != dns_id)
        return;

    int answers = m[6] << 8 | m[7];
    int o = skip_name(m, length, 12) + 4;           /* the question */

    if ((m[3] & 0x0F) != 0)
    {
        dns_state = 3;                              /* no such name */
        return;
    }

    for (int i = 0; i < answers && o + 10 <= length; i++)
    {
        o = skip_name(m, length, o);

        if (o + 10 > length)
            break;

        int type = m[o] << 8 | m[o + 1];
        int n = m[o + 8] << 8 | m[o + 9];

        o += 10;

        if (type == 1 && n == 4 && o + 4 <= length)
        {
            dns_answer = (unsigned int)(m[o] << 24 | m[o + 1] << 16 | m[o + 2] << 8 | m[o + 3]);
            dns_state = 2;

            scopy(dns_cache[dns_cache_next].name, dns_name, 64);
            dns_cache[dns_cache_next].ip = dns_answer;
            dns_cache_next = (dns_cache_next + 1) % DNS_CACHE;
            return;
        }

        o += n;                                     /* a CNAME etc.: keep looking */
    }

    dns_state = 3;
}

/* Is it already an address like 93.184.216.34? */
static int parse_ip(const char *s, unsigned int *ip)
{
    unsigned int v = 0;

    for (int part = 0; part < 4; part++)
    {
        int n = 0, digits = 0;

        while (*s >= '0' && *s <= '9')
        {
            n = n * 10 + (*s++ - '0');
            digits++;
        }

        if (!digits || n > 255)
            return 0;

        v = v << 8 | (unsigned int)n;

        if (part < 3 && *s++ != '.')
            return 0;
    }

    if (*s)
        return 0;

    *ip = v;
    return 1;
}

static void dns_start(const char *name)
{
    scopy(dns_name, name, sizeof(dns_name));
    dns_id = (unsigned short)net_random();
    dns_state = 1;
    dns_tries = 1;
    dns_send();
}

/* For the Terminal: look a name up, waiting up to 4 seconds. */
int net_resolve(const char *name, unsigned int *ip)
{
    if (parse_ip(name, ip) || dns_cached(name, ip))
        return 1;

    if (!configured)
        return 0;

    dns_start(name);

    unsigned int start = now();

    while (dns_state == 1 && now() - start < TIMER_HZ * 4)
    {
        net_poll();
        cpu_idle();
    }

    if (dns_state != 2)
        return 0;

    *ip = dns_answer;
    return 1;
}


/* ---------- TCP ---------- */

#define TCP_FIN 0x01
#define TCP_SYN 0x02
#define TCP_RST 0x04
#define TCP_PSH 0x08
#define TCP_ACK 0x10

enum { TCP_CLOSED, TCP_SYN_SENT, TCP_ESTABLISHED, TCP_DONE, TCP_FAILED };

struct tcp
{
    int state;
    unsigned int remote_ip;
    unsigned short local_port, remote_port;
    unsigned int iss, snd_una, snd_nxt, rcv_nxt;
    unsigned char out[8192];        /* what we send (request, TLS handshake) */
    int out_length;
    unsigned char *in;              /* what we receive */
    int in_length, in_capacity, in_limit;
    unsigned int last_send, started;
    int retries;
};

static struct tcp conn;             /* one connection at a time */

static void tcp_segment(struct tcp *c, int flags, unsigned int seq, const void *data, int length)
{
    unsigned char seg[1480];
    int hl = flags & TCP_SYN ? 24 : 20;

    if (length > 1460 - (hl - 20))
        length = 1460 - (hl - 20);

    for (int i = 0; i < hl; i++)
        seg[i] = 0;

    seg[0] = (unsigned char)(c->local_port >> 8);
    seg[1] = (unsigned char)c->local_port;
    seg[2] = (unsigned char)(c->remote_port >> 8);
    seg[3] = (unsigned char)c->remote_port;
    unsigned int s = htonl(seq), a = htonl(c->rcv_nxt);
    copy(seg + 4, &s, 4);
    copy(seg + 8, &a, 4);
    seg[12] = (unsigned char)((hl / 4) << 4);
    seg[13] = (unsigned char)flags;

    /* Window: how much more we can take. */
    int room = c->in_limit - c->in_length;
    if (room > 65535) room = 65535;
    if (room < 0) room = 0;
    seg[14] = (unsigned char)(room >> 8);
    seg[15] = (unsigned char)room;

    if (flags & TCP_SYN)
    {
        seg[20] = 2; seg[21] = 4; seg[22] = 1460 >> 8; seg[23] = 1460 & 0xFF;   /* MSS */
    }

    copy(seg + hl, data, length);

    unsigned short sum = transport_checksum(my_ip, c->remote_ip, PROTO_TCP, seg, hl + length);
    copy(seg + 16, &sum, 2);

    ip_send(c->remote_ip, PROTO_TCP, seg, hl + length);
    c->last_send = now();
}

/* Send what hasn't been acknowledged yet (the whole request). */
/* Send what hasn't been acknowledged yet (everything from snd_una). */
static void tcp_send_data(struct tcp *c)
{
    int sent = (int)(c->snd_una - (c->iss + 1));

    while (sent < c->out_length)
    {
        int n = c->out_length - sent;
        if (n > 1400)
            n = 1400;

        tcp_segment(c, TCP_ACK | TCP_PSH, c->iss + 1 + sent, c->out + sent, n);
        sent += n;
    }

    unsigned int end = c->iss + 1 + c->out_length;
    if ((int)(end - c->snd_nxt) > 0)
        c->snd_nxt = end;
}

/* Queue more to send; it goes out now if we're connected. */
static void tcp_write(struct tcp *c, const void *data, int length)
{
    int from = c->out_length;

    if (from + length > (int)sizeof(c->out))
        length = (int)sizeof(c->out) - from;

    copy(c->out + from, data, length);
    c->out_length += length;

    if (c->state != TCP_ESTABLISHED)
        return;                         /* sent when the connection opens */

    for (int sent = from; sent < c->out_length;)
    {
        int n = c->out_length - sent;
        if (n > 1400)
            n = 1400;
        tcp_segment(c, TCP_ACK | TCP_PSH, c->iss + 1 + sent, c->out + sent, n);
        sent += n;
    }

    c->snd_nxt = c->iss + 1 + c->out_length;
}

static int tcp_connect(unsigned int ip, unsigned short port, int limit)
{
    struct tcp *c = &conn;

    if (!c->in)
    {
        c->in_capacity = 64 * 1024;
        c->in = kmalloc(c->in_capacity);
        if (!c->in)
            return 0;
    }

    c->state = TCP_SYN_SENT;
    c->remote_ip = ip;
    c->remote_port = port;
    c->local_port = (unsigned short)(49152 + net_random() % 16000);
    c->iss = net_random();
    c->snd_una = c->iss;
    c->snd_nxt = c->iss + 1;
    c->rcv_nxt = 0;
    c->out_length = 0;
    c->in_length = 0;
    c->in_limit = limit;
    c->retries = 0;
    c->started = now();

    tcp_segment(c, TCP_SYN, c->iss, 0, 0);
    return 1;
}

static void tcp_receive(unsigned int src, const unsigned char *seg, int length)
{
    struct tcp *c = &conn;

    if (length < 20 || c->state == TCP_CLOSED || c->state == TCP_DONE || c->state == TCP_FAILED)
        return;

    int src_port = seg[0] << 8 | seg[1], dst_port = seg[2] << 8 | seg[3];

    if (src != c->remote_ip || src_port != c->remote_port || dst_port != c->local_port)
        return;

    unsigned int seq = ntohl(*(const unsigned int *)(seg + 4));
    unsigned int ack = ntohl(*(const unsigned int *)(seg + 8));
    int hl = (seg[12] >> 4) * 4;
    int flags = seg[13];
    const unsigned char *data = seg + hl;
    int n = length - hl;

    if (hl < 20 || n < 0)
        return;

    if (flags & TCP_RST)
    {
        c->state = TCP_FAILED;
        return;
    }

    if (c->state == TCP_SYN_SENT)
    {
        if ((flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK) && ack == c->iss + 1)
        {
            c->rcv_nxt = seq + 1;
            c->snd_una = ack;
            c->state = TCP_ESTABLISHED;
            c->retries = 0;
            tcp_send_data(c);                   /* the request, with the ACK */
        }
        return;
    }

    if (flags & TCP_ACK)
    {
        if ((int)(ack - c->snd_una) > 0 && (int)(ack - c->snd_nxt) <= 0)
        {
            c->snd_una = ack;
            c->retries = 0;
        }
    }

    int fin = (flags & TCP_FIN) != 0;

    if (seq == c->rcv_nxt)
    {
        if (n > 0)
        {
            /* Make room (up to the limit). */
            if (c->in_length + n > c->in_capacity && c->in_capacity < c->in_limit)
            {
                int cap = c->in_capacity * 2;
                while (cap < c->in_length + n)
                    cap *= 2;
                if (cap > c->in_limit)
                    cap = c->in_limit;

                unsigned char *bigger = kmalloc(cap);
                if (bigger)
                {
                    copy(bigger, c->in, c->in_length);
                    kfree(c->in);
                    c->in = bigger;
                    c->in_capacity = cap;
                }
            }

            int take = n;
            if (c->in_length + take > c->in_capacity)
                take = c->in_capacity - c->in_length;

            copy(c->in + c->in_length, data, take);
            c->in_length += take;
            c->rcv_nxt += (unsigned int)n;      /* anything past the limit is dropped */
        }

        if (fin)
        {
            c->rcv_nxt++;
            tcp_segment(c, TCP_ACK | TCP_FIN, c->snd_nxt, 0, 0);    /* done too */
            c->snd_nxt++;
            c->state = TCP_DONE;
            return;
        }

        if (n > 0)
            tcp_segment(c, TCP_ACK, c->snd_nxt, 0, 0);
    }
    else if (n > 0 || fin)
    {
        /* Out of order or repeated: tell them what we're waiting for. */
        tcp_segment(c, TCP_ACK, c->snd_nxt, 0, 0);
    }
}

/* Resend what got lost; give up eventually. */
static void tcp_timer(void)
{
    struct tcp *c = &conn;

    if (c->state != TCP_SYN_SENT && c->state != TCP_ESTABLISHED)
        return;

    unsigned int wait = (unsigned int)(TIMER_HZ / 2) << (c->retries < 4 ? c->retries : 4);

    if (now() - c->last_send < wait)
        return;

    if (++c->retries > 8 || now() - c->started > TIMER_HZ * 60)
    {
        c->state = TCP_FAILED;
        return;
    }

    if (c->state == TCP_SYN_SENT)
        tcp_segment(c, TCP_SYN, c->iss, 0, 0);
    else if ((int)(c->snd_nxt - c->snd_una) > 0)
        tcp_send_data(c);
    else
        tcp_segment(c, TCP_ACK, c->snd_nxt, 0, 0);  /* nudge: "still here" */
}


/* ---------- HTTP ---------- */

#define FETCH_LIMIT (24 * 1024 * 1024)  /* downloads (videos) up to 24MB */

enum { F_IDLE, F_WAIT_NET, F_DNS, F_CONNECTING, F_DONE, F_ERROR };

static struct
{
    int state;
    int owner;                          /* pid + 1, 0 = the system */
    int id;
    char url[512];
    char host[128];
    char path[400];
    int port;
    unsigned int ip;
    char request[8192];                 /* the request, cookies included */
    char post[1536];                    /* form data to send (POST), if post_length >= 0 */
    int post_length;
    int secure;                         /* https:// */
    int redirects;
    unsigned int started;
    /* results */
    int status;
    char error[96];
    char type[64];
    char location[512];
    unsigned char *body;
    int body_length;
    int notified;                       /* the app has been told it's finished */
    int cert_state;                     /* https: TLS_CERT_*, for the last connection */
    char cert_reason[96];
} fetch;

/* Close a connection we're done with (FIN), so the site isn't left waiting. */
static void tcp_hangup(struct tcp *c)
{
    if (c->state == TCP_ESTABLISHED)
    {
        tcp_segment(c, TCP_ACK | TCP_FIN, c->snd_nxt, 0, 0);
        c->snd_nxt++;
        c->state = TCP_DONE;
    }
}

static int fetch_counter = 0;

/* https: the encryption layer between TCP and HTTP. */
static struct tls tls;
static unsigned char *tls_rec, *tls_hs;
static unsigned char *plain;            /* decrypted response */
static int plain_length, plain_capacity, tls_consumed, request_sent;

static void tls_send_cb(void *ctx, const unsigned char *data, int length)
{
    (void)ctx;
    tcp_write(&conn, data, length);
}

static void tls_deliver_cb(void *ctx, const unsigned char *data, int length)
{
    (void)ctx;

    if (plain_length + length > plain_capacity && plain_capacity < FETCH_LIMIT)
    {
        int cap = plain_capacity ? plain_capacity * 2 : 64 * 1024;
        while (cap < plain_length + length)
            cap *= 2;
        if (cap > FETCH_LIMIT)
            cap = FETCH_LIMIT;

        unsigned char *bigger = kmalloc(cap);
        if (bigger)
        {
            copy(bigger, plain, plain_length);
            kfree(plain);
            plain = bigger;
            plain_capacity = cap;
        }
    }

    if (plain_length + length > plain_capacity)
        length = plain_capacity - plain_length;

    copy(plain + plain_length, data, length);
    plain_length += length;
}

static void fetch_fail(const char *why)
{
    scopy(fetch.error, why, sizeof(fetch.error));
    fetch.state = F_ERROR;
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int starts_nocase(const char *s, const char *p)
{
    while (*p)
        if (lower(*s++) != lower(*p++))
            return 0;
    return 1;
}

/* "http://host:port/path" -> parts. 0 if it's not http. */
static int parse_url(const char *url)
{
    const char *p = url;

    fetch.secure = 0;

    if (starts_nocase(p, "https://"))
    {
        fetch.secure = 1;
        p += 8;
    }
    else if (starts_nocase(p, "http://"))
        p += 7;

    int n = 0;
    while (*p && *p != '/' && *p != ':' && n < 127)
        fetch.host[n++] = *p++;
    fetch.host[n] = 0;

    fetch.port = fetch.secure ? 443 : 80;
    if (*p == ':')
    {
        p++;
        fetch.port = 0;
        while (*p >= '0' && *p <= '9')
            fetch.port = fetch.port * 10 + (*p++ - '0');
    }

    scopy(fetch.path, *p ? p : "/", sizeof(fetch.path));

    /* Drop "#anchor" parts: they're not sent to the server. */
    for (int i = 0; fetch.path[i]; i++)
        if (fetch.path[i] == '#')
            fetch.path[i] = 0;

    if (!fetch.host[0])
    {
        fetch_fail("That address doesn't have a site name in it.");
        return 0;
    }

    return 1;
}

static void fetch_connect(void)
{
    char *r = fetch.request;

    r[0] = 0;
    /* "Lynx" tells sites we're a text browser, so they send simple pages
       (Google, for one, then sends its basic HTML version). */
    char length[16] = "0";
    int post = fetch.post_length >= 0;
    static char cookie_line[4096];

    cookies_header(fetch.host, fetch.path, fetch.secure, 0, cookie_line, sizeof(cookie_line));

    if (post)
    {
        /* Content-Length as text */
        int v = fetch.post_length, k = 0;
        char rev[12];
        do { rev[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 11);
        for (int i = 0; i < k; i++)
            length[i] = rev[k - 1 - i];
        length[k] = 0;
    }

    const char *parts[] = {
        post ? "POST " : "GET ", fetch.path, " HTTP/1.1\r\nHost: ", fetch.host,
        "\r\nUser-Agent: Lynx/2.9.0 MatrixOS/1.9\r\nAccept: text/html, text/plain, */*\r\n"
        "Accept-Language: en\r\nAccept-Encoding: identity\r\nConnection: close\r\n",
        cookie_line[0] ? "Cookie: " : "", cookie_line, cookie_line[0] ? "\r\n" : "",
        post ? "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: " : "",
        post ? length : "", post ? "\r\n" : "",
        "\r\n", post ? fetch.post : "",
    };

    for (unsigned int i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
    {
        int n = slen(r);
        scopy(r + n, parts[i], (int)sizeof(fetch.request) - n);
    }

    if (!tcp_connect(fetch.ip, (unsigned short)fetch.port, FETCH_LIMIT))
    {
        fetch_fail("Not enough memory.");
        return;
    }

    plain_length = 0;
    tls_consumed = 0;
    request_sent = 0;

    if (fetch.secure)
    {
        if (!tls_rec)
        {
            tls_rec = kmalloc(TLS_RECORD_BUF);
            tls_hs = kmalloc(TLS_HS_BUF);
        }

        if (!tls_rec || !tls_hs)
        {
            fetch_fail("Not enough memory.");
            return;
        }

        tls.send = tls_send_cb;
        tls.deliver = tls_deliver_cb;
        tls.ctx = 0;
        tls_start(&tls, fetch.host, tls_rec, tls_hs);       /* queues the ClientHello */
    }
    else
        tcp_write(&conn, r, slen(r));

    fetch.state = F_CONNECTING;
}

static void fetch_begin(void)
{
    if (!parse_url(fetch.url))
        return;

    if (!configured)
    {
        fetch.state = F_WAIT_NET;
        return;
    }

    if (parse_ip(fetch.host, &fetch.ip) || dns_cached(fetch.host, &fetch.ip))
    {
        fetch_connect();
        return;
    }

    dns_start(fetch.host);
    fetch.state = F_DNS;
}

/* Find a header's value in the response head. */
static int header(const unsigned char *head, int length, const char *name, char *out, int max)
{
    int k = slen(name);

    for (int i = 0; i + k < length; i++)
    {
        if ((i == 0 || head[i - 1] == '\n') && starts_nocase((const char *)head + i, name) &&
            head[i + k] == ':')
        {
            int j = i + k + 1, o = 0;

            while (j < length && head[j] == ' ')
                j++;
            while (j < length && head[j] != '\r' && head[j] != '\n' && o < max - 1)
                out[o++] = (char)head[j++];
            out[o] = 0;
            return 1;
        }
    }

    out[0] = 0;
    return 0;
}

/* "Transfer-Encoding: chunked": glue the pieces back together in place. */
static int unchunk(unsigned char *b, int length)
{
    int in = 0, out = 0;

    while (in < length)
    {
        int size = 0, digits = 0;

        while (in < length)
        {
            int c = lower(b[in]);

            if (c >= '0' && c <= '9') size = size * 16 + (c - '0');
            else if (c >= 'a' && c <= 'f') size = size * 16 + (c - 'a' + 10);
            else break;
            in++;
            digits++;
        }

        while (in < length && b[in] != '\n')
            in++;
        in++;

        if (!digits || size == 0)
            break;

        if (in + size > length)
            size = length - in;

        for (int i = 0; i < size; i++)
            b[out++] = b[in + i];

        in += size + 2;                             /* data, then CRLF */
    }

    return out;
}

static void fetch_finish(void)
{
    struct tcp *c = &conn;
    unsigned char *r = fetch.secure ? plain : c->in;
    int length = fetch.secure ? plain_length : c->in_length;

    if (!r)
        length = 0;
    int head_end = -1;

    for (int i = 0; i + 3 < length; i++)
        if (r[i] == '\r' && r[i + 1] == '\n' && r[i + 2] == '\r' && r[i + 3] == '\n')
        {
            head_end = i + 4;
            break;
        }

    if (head_end < 0 || length < 12 || !starts_nocase((const char *)r, "HTTP/"))
    {
        fetch_fail("The site sent something that isn't a web page.");
        return;
    }

    /* "HTTP/1.1 200 OK" */
    int i = 0;
    while (i < length && r[i] != ' ')
        i++;
    fetch.status = 0;
    while (++i < length && r[i] >= '0' && r[i] <= '9')
        fetch.status = fetch.status * 10 + (r[i] - '0');

    header(r, head_end, "Content-Type", fetch.type, sizeof(fetch.type));
    header(r, head_end, "Location", fetch.location, sizeof(fetch.location));

    char te[32];
    header(r, head_end, "Transfer-Encoding", te, sizeof(te));

    /* Cookies the site wants remembered (there can be many Set-Cookie lines). */
    for (int at = 0; at < head_end; at++)
    {
        if ((at == 0 || r[at - 1] == '\n') && starts_nocase((const char *)r + at, "Set-Cookie:"))
        {
            static char line[1024];
            int j = at + 11, o = 0;
            while (j < head_end && r[j] == ' ')
                j++;
            while (j < head_end && r[j] != '\r' && r[j] != '\n' && o < (int)sizeof(line) - 1)
                line[o++] = (char)r[j++];
            line[o] = 0;
            cookies_set(fetch.host, fetch.path, fetch.secure, line, 0);
        }
    }

    /* Follow redirects (to http:// addresses). */
    if (fetch.status >= 300 && fetch.status < 400 && fetch.location[0] && fetch.redirects < 6)
    {
        char next[512];

        /* After a form is sent, a redirect is fetched normally (except 307/308). */
        if (fetch.status != 307 && fetch.status != 308)
            fetch.post_length = -1;

        if (fetch.location[0] == '/')
        {
            scopy(next, fetch.secure ? "https://" : "http://", sizeof(next));
            int n = slen(next);
            scopy(next + n, fetch.host, (int)sizeof(next) - n);
            n = slen(next);
            scopy(next + n, fetch.location, (int)sizeof(next) - n);
        }
        else
            scopy(next, fetch.location, sizeof(next));

        fetch.redirects++;
        scopy(fetch.url, next, sizeof(fetch.url));
        fetch_begin();
        return;
    }

    /* The page itself. */
    int body_length = length - head_end;

    kfree(fetch.body);
    fetch.body = kmalloc(body_length + 1);

    if (!fetch.body)
    {
        fetch_fail("The page is too big to fit in memory.");
        return;
    }

    copy(fetch.body, r + head_end, body_length);

    if (starts_nocase(te, "chunked"))
        body_length = unchunk(fetch.body, body_length);

    fetch.body[body_length] = 0;
    fetch.body_length = body_length;
    fetch.state = F_DONE;
    fetch.cert_state = fetch.secure ? tls.cert_state : TLS_CERT_UNKNOWN;
    scopy(fetch.cert_reason, fetch.secure ? tls.cert_reason : "", sizeof(fetch.cert_reason));
}

static void fetch_step(void)
{
    if (fetch.state == F_IDLE)
        return;

    if ((fetch.state == F_DONE || fetch.state == F_ERROR))
        goto finished;

    if (now() - fetch.started > TIMER_HZ * 45)
    {
        fetch_fail("The site took too long to answer.");
        return;
    }

    switch (fetch.state)
    {
    case F_WAIT_NET:
        if (configured)
            fetch_begin();
        else if (!nic_present())
            fetch_fail("No network card found. Start QEMU with a network card (see the README).");
        else if (now() - fetch.started > TIMER_HZ * 10)
            fetch_fail("Couldn't connect to the network (no address from DHCP).");
        break;

    case F_DNS:
        if (dns_state == 2)
        {
            fetch.ip = dns_answer;
            fetch_connect();
        }
        else if (dns_state == 3)
        {
            fetch_fail("Couldn't find that site (no such name).");
        }
        else if (now() - dns_sent_at > TIMER_HZ * 2)
        {
            if (++dns_tries > 3)
                fetch_fail("Couldn't find that site (the name server didn't answer).");
            else
                dns_send();
        }
        break;

    case F_CONNECTING:
        if (fetch.secure)
        {
            /* Feed what arrived to TLS; send the request once it's ready. */
            if (conn.in_length > tls_consumed)
            {
                tls_receive(&tls, conn.in + tls_consumed, conn.in_length - tls_consumed);
                tls_consumed = conn.in_length;
            }

            if (tls.state == TLS_CONNECTED && !request_sent)
            {
                tls_write(&tls, (const unsigned char *)fetch.request, slen(fetch.request));
                request_sent = 1;
            }

            if (tls.state == TLS_FAILED)
            {
                fetch_fail(tls.error);
                conn.state = TCP_CLOSED;
                break;
            }

            if ((tls.state == TLS_CLOSED || conn.state == TCP_DONE) && request_sent)
            {
                tcp_hangup(&conn);              /* the site said goodbye: so do we */
                fetch_finish();
                break;
            }

            if (conn.state == TCP_DONE)
            {
                fetch_fail("The site closed the secure connection.");
                break;
            }
        }

        if (fetch.state != F_CONNECTING)
            break;

        if (!fetch.secure && conn.state == TCP_DONE)
            fetch_finish();
        else if (conn.state == TCP_FAILED)
            fetch_fail(conn.rcv_nxt ? "The connection broke." : "The site refused the connection.");
        break;
    }

finished:
    if ((fetch.state == F_DONE || fetch.state == F_ERROR) && fetch.owner && !fetch.notified)
    {
        struct app_event e = { EVENT_APP_NET, 0, 0, fetch.id, 0 };
        proc_send_event(fetch.owner - 1, &e);
        fetch.notified = 1;
    }
}

int net_fetch(const char *url, const char *post, int owner)
{
    tcp_hangup(&conn);                  /* end the last connection politely */

    fetch.post_length = -1;
    if (post)
    {
        scopy(fetch.post, post, sizeof(fetch.post));
        fetch.post_length = slen(fetch.post);
    }

    conn.state = TCP_CLOSED;            /* drop anything in progress */

    fetch.state = F_IDLE;
    fetch.owner = owner;
    fetch.id = ++fetch_counter;
    fetch.redirects = 0;
    fetch.status = 0;
    fetch.error[0] = 0;
    fetch.type[0] = 0;
    fetch.location[0] = 0;
    fetch.body_length = 0;
    fetch.notified = 0;
    fetch.started = now();
    scopy(fetch.url, url, sizeof(fetch.url));

    fetch.state = F_WAIT_NET;           /* fetch_begin() needs a state to replace */
    fetch_begin();
    return fetch.id;                    /* net_poll() tells the app when it's done */
}

/* An app's fetch is under way (or finished but not yet told): leave the line alone. */
int net_fetch_busy(void)
{
    if (fetch.state == F_WAIT_NET || fetch.state == F_DNS || fetch.state == F_CONNECTING)
        return 1;
    return fetch.owner && (fetch.state == F_DONE || fetch.state == F_ERROR) &&
           (!fetch.notified || now() - fetch.started < 300);
}

void net_fetch_cancel(int owner)
{
    if (fetch.owner == owner && fetch.state != F_DONE && fetch.state != F_ERROR)
    {
        conn.state = TCP_CLOSED;
        fetch.state = F_IDLE;
    }

    if (fetch.owner == owner)
        fetch.owner = 0;
}

/* Was the site really who it said (https)? 1 = yes, 0 = couldn't be confirmed
   (reason says why), -1 = not a secure fetch (or still loading). */
int net_fetch_security(int id, char *reason, int max)
{
    if (id != fetch.id || fetch.state != F_DONE || !fetch.secure)
        return -1;
    scopy(reason, fetch.cert_reason, max);
    return fetch.cert_state == TLS_CERT_TRUSTED ? 1 : 0;
}

/* What happened to a fetch. Copies the page into buf (if given). */
int net_fetch_result(int id, struct app_fetch_info *info, char *buf, int max)
{
    if (id != fetch.id)
        return -1;

    info->state = fetch.state == F_DONE ? FETCH_DONE : fetch.state == F_ERROR ? FETCH_FAILED : FETCH_LOADING;
    info->status = fetch.status;
    info->length = fetch.state == F_DONE ? fetch.body_length : fetch.secure ? plain_length : conn.in_length;
    scopy(info->url, fetch.url, sizeof(info->url));
    scopy(info->error, fetch.error, sizeof(info->error));
    scopy(info->type, fetch.type, sizeof(info->type));
    scopy(info->location, fetch.location, sizeof(info->location));

    if (fetch.state != F_DONE || !buf)
        return 0;

    int n = fetch.body_length < max ? fetch.body_length : max;
    copy(buf, fetch.body, n);
    return n;
}


/* ---------- receiving and the main loop ---------- */

static unsigned char rx_frame[2048];

static void ip_receive(const unsigned char *data, int length)
{
    if (length < 20 || (data[0] >> 4) != 4)
        return;

    int hl = (data[0] & 15) * 4;
    int total = data[2] << 8 | data[3];

    if (hl < 20 || total > length || total < hl)
        return;

    if (data[6] & 0x3F || data[7])
        return;                                     /* fragments: not supported */

    unsigned int src = (unsigned int)(data[12] << 24 | data[13] << 16 | data[14] << 8 | data[15]);
    unsigned int dst = (unsigned int)(data[16] << 24 | data[17] << 16 | data[18] << 8 | data[19]);

    if (configured && dst != my_ip && dst != 0xFFFFFFFF && (dst | netmask) != 0xFFFFFFFF)
        return;

    switch (data[9])
    {
    case PROTO_ICMP: icmp_receive(src, data + hl, total - hl); break;
    case PROTO_UDP:  udp_receive(data + hl, total - hl); break;
    case PROTO_TCP:  tcp_receive(src, data + hl, total - hl); break;
    }
}

void net_poll(void)
{
    cookies_tick();

    if (!ready)
    {
        fetch_step();                   /* lets a fetch fail with a clear message */
        return;
    }

    for (int budget = 0; budget < 64; budget++)
    {
        int n = nic_receive(rx_frame, sizeof(rx_frame));

        if (n == 0)
            break;
        if (n < 14)
            continue;

        int type = rx_frame[12] << 8 | rx_frame[13];

        if (type == ETH_ARP)
            arp_receive(rx_frame + 14, n - 14);
        else if (type == ETH_IP)
            ip_receive(rx_frame + 14, n - 14);
    }

    /* Getting an address. If DHCP gets no answer after a few tries, use
       the addresses QEMU's built-in network always hands out. */
    if (!configured && dhcp_tries >= 4 && dhcp_state != DHCP_BOUND)
    {
        my_ip = 0x0A00020F;                 /* 10.0.2.15 */
        netmask = 0xFFFFFF00;
        gateway = 0x0A000202;               /* 10.0.2.2 */
        dns_server = 0x0A000203;            /* 10.0.2.3 */
        configured = 1;
        dhcp_state = DHCP_BOUND;
    }

    if (dhcp_state == DHCP_OFF && dhcp_tries < 1000)
        dhcp_start();
    else if ((dhcp_state == DHCP_DISCOVERING || dhcp_state == DHCP_REQUESTING) &&
             now() - dhcp_sent_at > TIMER_HZ * 3)
        dhcp_start();

    tcp_timer();
    fetch_step();
}

void net_init(void)
{
    load_roots();

    if (!nic_init())
        return;

    nic_mac(my_mac);
    random_state ^= (unsigned int)my_mac[5] << 16 | my_mac[4] << 8 | my_mac[3];
    ready = 1;
    net_poll();                                     /* starts DHCP */
}

void net_info(struct app_net_info *out)
{
    out->card = nic_present();
    out->connected = configured;
    out->ip = my_ip;
    out->gateway = gateway;
    out->dns = dns_server;
    out->netmask = netmask;
    nic_mac(out->mac);
    out->mac[6] = out->mac[7] = 0;
    scopy(out->device, nic_name(), sizeof(out->device));
}

/* For the Terminal: 0 not started, 1 asking, 2 offered, 3 got an address. */
int net_dhcp_state(int *tries)
{
    *tries = dhcp_tries;
    return dhcp_state;
}

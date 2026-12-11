/*
 * MatrixOS network card driver: Intel PRO/1000 (e1000) and 82574L (e1000e)
 *
 * The network card QEMU (and VirtualBox, and many real PCs) provide.
 * MatrixOS gives the card two rings of buffers in memory: it puts
 * packets it receives into the receive ring, and sends whatever we put
 * in the transmit ring. We check the rings often (polling), so the card
 * doesn't need an interrupt.
 */
#include "../include/matrixos.h"

#define REG_CTRL   0x0000
#define REG_STATUS 0x0008
#define REG_EERD   0x0014
#define REG_IMC    0x00D8
#define REG_RCTL   0x0100
#define REG_TCTL   0x0400
#define REG_TIPG   0x0410
#define REG_RDBAL  0x2800
#define REG_RDBAH  0x2804
#define REG_RDLEN  0x2808
#define REG_RDH    0x2810
#define REG_RDT    0x2818
#define REG_TDBAL  0x3800
#define REG_TDBAH  0x3804
#define REG_TDLEN  0x3808
#define REG_TDH    0x3810
#define REG_TDT    0x3818
#define REG_MTA    0x5200
#define REG_RAL    0x5400
#define REG_RAH    0x5404

#define CTRL_ASDE  (1 << 5)
#define CTRL_SLU   (1 << 6)
#define CTRL_RST   (1 << 26)

#define RCTL_EN    (1 << 1)
#define RCTL_BAM   (1 << 15)
#define RCTL_SECRC (1 << 26)

#define TCTL_EN    (1 << 1)
#define TCTL_PSP   (1 << 3)

#define RX_COUNT   32
#define TX_COUNT   16
#define BUF_SIZE   2048

struct rx_desc
{
    unsigned int addr_lo, addr_hi;
    unsigned short length, checksum;
    unsigned char status, errors;
    unsigned short special;
} __attribute__((packed));

struct tx_desc
{
    unsigned int addr_lo, addr_hi;
    unsigned short length;
    unsigned char cso, cmd, status, css;
    unsigned short special;
} __attribute__((packed));

static volatile unsigned char *mmio = 0;
static struct rx_desc *rx;
static struct tx_desc *tx;
static unsigned char *rx_buf[RX_COUNT];
static unsigned char *tx_buf[TX_COUNT];
static int rx_next = 0, tx_next = 0;
static unsigned char mac[6];
static int present = 0;
static unsigned int sent_count = 0, received_count = 0, send_failed = 0, bad_count = 0;
static const char *model = "";

static unsigned int rd(int reg)
{
    return *(volatile unsigned int *)(mmio + reg);
}

static void wr(int reg, unsigned int value)
{
    *(volatile unsigned int *)(mmio + reg) = value;
}

static int newer;                       /* 82574 (e1000e): another EEPROM register layout */

static unsigned short eeprom_read(int word)
{
    if (newer)
        wr(REG_EERD, ((unsigned int)word << 2) | 1);
    else
        wr(REG_EERD, ((unsigned int)word << 8) | 1);

    for (int i = 0; i < 100000; i++)
    {
        unsigned int v = rd(REG_EERD);

        if (v & (newer ? (1 << 1) : (1 << 4)))
            return (unsigned short)(v >> 16);
    }

    return 0;
}

int e1000_init(void)
{
    static const struct { unsigned short device; const char *name; } cards[] = {
        { 0x100E, "Intel PRO/1000 (82540EM)" },
        { 0x100F, "Intel PRO/1000 (82545EM)" },
        { 0x1004, "Intel PRO/1000 (82543GC)" },
        { 0x1026, "Intel PRO/1000 (82545GM)" },
        { 0x1076, "Intel PRO/1000 (82541GI)" },
        { 0x107C, "Intel PRO/1000 (82541PI)" },
        { 0x10D3, "Intel 82574L (e1000e)" },
    };
    int bus = 0, dev = 0, fn = 0, found = 0;

    for (unsigned int i = 0; i < sizeof(cards) / sizeof(cards[0]) && !found; i++)
    {
        if (pci_find(0x8086, cards[i].device, &bus, &dev, &fn))
        {
            found = 1;
            model = cards[i].name;
            newer = cards[i].device == 0x10D3;
        }
    }

    if (!found)
        return 0;

    unsigned int bar = pci_read(bus, dev, fn, 0x10);

    if (bar & 1)
        return 0;                                   /* we need the memory BAR */

    mmio = (volatile unsigned char *)(bar & 0xFFFFFFF0);

    /* Let the card read and write memory (bus mastering). */
    pci_write(bus, dev, fn, 0x04, pci_read(bus, dev, fn, 0x04) | 0x06);

    /* Reset, then link up. */
    wr(REG_IMC, 0xFFFFFFFF);
    wr(REG_CTRL, rd(REG_CTRL) | CTRL_RST);
    for (int i = 0; i < 100000 && (rd(REG_CTRL) & CTRL_RST); i++)
        io_wait();
    wr(REG_IMC, 0xFFFFFFFF);
    wr(REG_CTRL, (rd(REG_CTRL) | CTRL_SLU | CTRL_ASDE) & ~(1u << 3) & ~(1u << 31));

    /* Our hardware address. */
    unsigned int ral = rd(REG_RAL), rah = rd(REG_RAH);

    if (rah & 0x80000000u)
    {
        for (int i = 0; i < 4; i++)
            mac[i] = (unsigned char)(ral >> (i * 8));
        mac[4] = (unsigned char)rah;
        mac[5] = (unsigned char)(rah >> 8);
    }
    else
    {
        for (int i = 0; i < 3; i++)
        {
            unsigned short w = eeprom_read(i);
            mac[i * 2] = (unsigned char)w;
            mac[i * 2 + 1] = (unsigned char)(w >> 8);
        }

        wr(REG_RAL, mac[0] | mac[1] << 8 | mac[2] << 16 | (unsigned int)mac[3] << 24);
        wr(REG_RAH, mac[4] | mac[5] << 8 | 0x80000000u);
    }

    for (int i = 0; i < 128; i++)
        wr(REG_MTA + i * 4, 0);

    /* Receive ring. */
    void *raw;
    rx = kmalloc_aligned(RX_COUNT * sizeof(struct rx_desc), 128, &raw);
    tx = kmalloc_aligned(TX_COUNT * sizeof(struct tx_desc), 128, &raw);

    if (!rx || !tx)
        return 0;

    for (int i = 0; i < RX_COUNT; i++)
    {
        rx_buf[i] = kmalloc(BUF_SIZE);
        if (!rx_buf[i])
            return 0;
        /* Clear the whole slot: the card only writes some of it, and
           left-over memory in "errors" would make good frames look bad. */
        rx[i].addr_lo = (unsigned int)rx_buf[i];
        rx[i].addr_hi = 0;
        rx[i].length = 0;
        rx[i].checksum = 0;
        rx[i].status = 0;
        rx[i].errors = 0;
        rx[i].special = 0;
    }

    wr(REG_RDBAL, (unsigned int)rx);
    wr(REG_RDBAH, 0);
    wr(REG_RDLEN, RX_COUNT * sizeof(struct rx_desc));
    wr(REG_RDH, 0);
    wr(REG_RDT, RX_COUNT - 1);
    wr(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);      /* 2048-byte buffers */

    /* Transmit ring. */
    for (int i = 0; i < TX_COUNT; i++)
    {
        tx_buf[i] = kmalloc(BUF_SIZE);
        if (!tx_buf[i])
            return 0;
        tx[i].addr_lo = (unsigned int)tx_buf[i];
        tx[i].addr_hi = 0;
        tx[i].length = 0;
        tx[i].cso = 0;
        tx[i].cmd = 0;
        tx[i].css = 0;
        tx[i].special = 0;
        tx[i].status = 1;                               /* "done": free to use */
    }

    wr(REG_TDBAL, (unsigned int)tx);
    wr(REG_TDBAH, 0);
    wr(REG_TDLEN, TX_COUNT * sizeof(struct tx_desc));
    wr(REG_TDH, 0);
    wr(REG_TDT, 0);
    wr(REG_TCTL, TCTL_EN | TCTL_PSP | (0x0F << 4) | (0x40 << 12));
    wr(REG_TIPG, 0x0060200A);

    present = 1;
    return 1;
}

int e1000_present(void) { return present; }
const char *e1000_name(void) { return present ? model : "none"; }
void e1000_mac(unsigned char out[6]) { for (int i = 0; i < 6; i++) out[i] = mac[i]; }

int e1000_link_up(void)
{
    return present && (rd(REG_STATUS) & 2);
}

int e1000_send(const void *frame, int length)
{
    if (!present || length > BUF_SIZE)
        return 0;

    struct tx_desc *d = &tx[tx_next];

    /* Wait for the slot to be free (it nearly always is). */
    for (int i = 0; i < 100000 && !(d->status & 1); i++)
        ;

    if (!(d->status & 1))
    {
        send_failed++;
        return 0;
    }

    const unsigned char *src = frame;
    for (int i = 0; i < length; i++)
        tx_buf[tx_next][i] = src[i];

    d->length = (unsigned short)(length < 60 ? 60 : length);   /* minimum Ethernet frame */
    for (int i = length; i < 60; i++)
        tx_buf[tx_next][i] = 0;
    d->cso = 0;
    d->css = 0;
    d->special = 0;
    d->cmd = 0x01 | 0x02 | 0x08;                        /* end of packet, add CRC, report */
    d->status = 0;

    tx_next = (tx_next + 1) % TX_COUNT;
    wr(REG_TDT, tx_next);
    sent_count++;
    return 1;
}

/* Copy the next received frame into buf. Returns its length, 0 if none. */
int e1000_receive(void *buf, int max)
{
    if (!present)
        return 0;

    struct rx_desc *d = &rx[rx_next];

    if (!(d->status & 1))
        return 0;

    int length = d->length;

    if (length > max)
        length = max;

    unsigned char *dst = buf;
    for (int i = 0; i < length; i++)
        dst[i] = rx_buf[rx_next][i];

    if (!(d->status & 2) || d->errors)
    {
        length = 0;                                     /* bad or partial frame: skip it */
        bad_count++;
    }
    else
        received_count++;

    d->status = 0;
    d->errors = 0;
    d->length = 0;
    wr(REG_RDT, rx_next);
    rx_next = (rx_next + 1) % RX_COUNT;

    return length ? length : -1;
}

/* For the Terminal's "net" command: what the card is doing. */
void e1000_debug(unsigned int out[10])
{
    out[0] = sent_count;
    out[1] = received_count;
    out[2] = send_failed;
    out[3] = bad_count;
    out[4] = present ? rd(REG_STATUS) : 0;
    out[5] = present ? rd(REG_RCTL) : 0;
    out[6] = present ? rd(REG_RDH) : 0;
    out[7] = present ? rd(REG_RDT) : 0;
    out[8] = present ? rd(REG_TDH) : 0;
    out[9] = present ? rd(REG_TDT) : 0;
}

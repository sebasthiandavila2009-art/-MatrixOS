/*
 * MatrixOS network card driver: Realtek RTL8139
 *
 * A very common 100Mbit card (QEMU: -nic user,model=rtl8139, and many
 * real PCs and boards from the 2000s). The card writes everything it
 * receives into one 8KB ring in memory; we send from 4 buffers it takes
 * turns with. Like the e1000 driver, it's checked often (polling), so no
 * interrupt is needed.
 */
#include "../include/matrixos.h"

#define R_MAC      0x00
#define R_TSD      0x10                     /* 4 x transmit status/length */
#define R_TSAD     0x20                     /* 4 x transmit buffer address */
#define R_RBSTART  0x30
#define R_CR       0x37
#define R_CAPR     0x38
#define R_IMR      0x3C
#define R_ISR      0x3E
#define R_TCR      0x40
#define R_RCR      0x44
#define R_CONFIG1  0x52
#define R_MSR      0x58

#define CR_BUFE    0x01                     /* receive ring empty */
#define CR_TE      0x04
#define CR_RE      0x08
#define CR_RST     0x10

#define RX_SIZE    8192
#define TX_SIZE    1536

static unsigned short io;
static int present;
static unsigned char mac[6];
static unsigned char *rx_ring;              /* RX_SIZE + room for a frame past the end */
static unsigned char *tx_buf[4];
static int tx_next;
static unsigned int rx_offset;
static unsigned int sent_count, received_count, send_failed, bad_count;

int rtl8139_init(void)
{
    int bus, dev, fn;

    if (!pci_find(0x10EC, 0x8139, &bus, &dev, &fn))
        return 0;

    unsigned int bar = pci_read(bus, dev, fn, 0x10);
    if (!(bar & 1))
        return 0;                                   /* we use the I/O ports */
    io = (unsigned short)(bar & 0xFFFC);

    /* I/O ports and bus mastering on. */
    pci_write(bus, dev, fn, 0x04, pci_read(bus, dev, fn, 0x04) | 0x5);

    outb(io + R_CONFIG1, 0);                        /* power on */
    outb(io + R_CR, CR_RST);
    for (int i = 0; i < 100000 && (inb(io + R_CR) & CR_RST); i++)
        io_wait();

    for (int i = 0; i < 6; i++)
        mac[i] = inb(io + R_MAC + i);

    rx_ring = kmalloc(RX_SIZE + 16 + 1536);
    for (int i = 0; i < 4; i++)
        tx_buf[i] = kmalloc(TX_SIZE);
    if (!rx_ring || !tx_buf[3])
        return 0;

    outl(io + R_RBSTART, (unsigned int)rx_ring);
    outw(io + R_IMR, 0);                            /* no interrupts: we poll */
    outw(io + R_ISR, 0xFFFF);
    outb(io + R_CR, CR_RE | CR_TE);
    /* Accept: our address, broadcast, multicast; 8KB ring; write past the
       end instead of wrapping (so a frame is always in one piece). */
    outl(io + R_RCR, 0x0E | (1 << 7) | (7 << 8) | (7 << 13));
    outl(io + R_TCR, (6 << 8));                     /* max DMA burst */

    rx_offset = 0;
    tx_next = 0;
    present = 1;
    return 1;
}

int rtl8139_present(void) { return present; }
void rtl8139_mac(unsigned char out[6]) { for (int i = 0; i < 6; i++) out[i] = mac[i]; }

int rtl8139_link_up(void)
{
    return present && !(inb(io + R_MSR) & 0x04);    /* LINKB: 0 = link */
}

int rtl8139_send(const void *frame, int length)
{
    if (!present || length > TX_SIZE)
        return 0;

    /* Wait until the card is done with this buffer (OWN set). */
    unsigned int port = io + R_TSD + tx_next * 4;
    for (int i = 0; i < 100000 && inl(port) && !(inl(port) & (1 << 13)); i++)
        ;

    const unsigned char *src = frame;
    for (int i = 0; i < length; i++)
        tx_buf[tx_next][i] = src[i];
    for (int i = length; i < 60; i++)
        tx_buf[tx_next][i] = 0;
    if (length < 60)
        length = 60;

    outl(io + R_TSAD + tx_next * 4, (unsigned int)tx_buf[tx_next]);
    outl(port, (unsigned int)length);               /* clears OWN: send */
    tx_next = (tx_next + 1) & 3;
    sent_count++;
    return 1;
}

/* Copy the next received frame into buf. Its length, 0 if none, -1 if skipped. */
int rtl8139_receive(void *buf, int max)
{
    if (!present || (inb(io + R_CR) & CR_BUFE))
        return 0;

    unsigned char *p = rx_ring + rx_offset;
    unsigned int status = p[0] | (p[1] << 8);
    unsigned int length = p[2] | (p[3] << 8);        /* includes the 4-byte CRC */
    int got = -1;

    if (!(status & 1) || length < 18 || length > 1522)
    {
        /* Something's off: start the ring over. */
        bad_count++;
        outb(io + R_CR, CR_TE);
        outb(io + R_CR, CR_RE | CR_TE);
        outl(io + R_RCR, 0x0E | (1 << 7) | (7 << 8) | (7 << 13));
        rx_offset = 0;
        return -1;
    }

    unsigned int n = length - 4;
    if ((int)n > max)
        n = (unsigned int)max;
    unsigned char *dst = buf;
    for (unsigned int i = 0; i < n; i++)
        dst[i] = p[4 + i];
    got = (int)n;
    received_count++;

    rx_offset = (rx_offset + length + 4 + 3) & ~3u;
    if (rx_offset >= RX_SIZE)
        rx_offset -= RX_SIZE;
    outw(io + R_CAPR, (unsigned short)(rx_offset - 16));
    outw(io + R_ISR, 0x0001);
    return got;
}

void rtl8139_debug(unsigned int out[10])
{
    out[0] = sent_count;
    out[1] = received_count;
    out[2] = send_failed;
    out[3] = bad_count;
    out[4] = present ? inb(io + R_MSR) : 0;
    out[5] = present ? inl(io + R_RCR) : 0;
    out[6] = present ? inw(io + R_CAPR) : 0;
    out[7] = rx_offset;
    out[8] = present ? inb(io + R_CR) : 0;
    out[9] = tx_next;
}

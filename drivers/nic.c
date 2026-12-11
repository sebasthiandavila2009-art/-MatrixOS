/*
 * MatrixOS network cards: whichever one this computer has.
 *
 *   Intel PRO/1000 and 82574L (drivers/e1000.c)
 *   Realtek RTL8139           (drivers/rtl8139.c)
 *
 * The network code (kernel/net.c) only uses the nic_* functions here.
 */
#include "../include/matrixos.h"

int e1000_init(void);
int e1000_present(void);
const char *e1000_name(void);
void e1000_mac(unsigned char out[6]);
int e1000_link_up(void);
int e1000_send(const void *frame, int length);
int e1000_receive(void *buf, int max);
void e1000_debug(unsigned int out[10]);

int rtl8139_init(void);
int rtl8139_present(void);
void rtl8139_mac(unsigned char out[6]);
int rtl8139_link_up(void);
int rtl8139_send(const void *frame, int length);
int rtl8139_receive(void *buf, int max);
void rtl8139_debug(unsigned int out[10]);

enum { CARD_NONE, CARD_E1000, CARD_RTL8139 };
static int card = CARD_NONE;

int nic_init(void)
{
    if (e1000_init())
        card = CARD_E1000;
    else if (rtl8139_init())
        card = CARD_RTL8139;
    return card != CARD_NONE;
}

int nic_present(void) { return card != CARD_NONE; }

const char *nic_name(void)
{
    return card == CARD_E1000 ? e1000_name() : card == CARD_RTL8139 ? "Realtek RTL8139" : "none";
}

void nic_mac(unsigned char out[6])
{
    if (card == CARD_RTL8139) rtl8139_mac(out);
    else e1000_mac(out);
}

int nic_link_up(void)
{
    return card == CARD_E1000 ? e1000_link_up() : card == CARD_RTL8139 ? rtl8139_link_up() : 0;
}

int nic_send(const void *frame, int length)
{
    return card == CARD_E1000 ? e1000_send(frame, length) : card == CARD_RTL8139 ? rtl8139_send(frame, length) : 0;
}

int nic_receive(void *buf, int max)
{
    return card == CARD_E1000 ? e1000_receive(buf, max) : card == CARD_RTL8139 ? rtl8139_receive(buf, max) : 0;
}

void nic_debug(unsigned int out[10])
{
    for (int i = 0; i < 10; i++)
        out[i] = 0;
    if (card == CARD_E1000) e1000_debug(out);
    else if (card == CARD_RTL8139) rtl8139_debug(out);
}

/*
 * MatrixOS PCI
 *
 * Reads the configuration space of PCI devices through the standard
 * ports 0xCF8 (address) and 0xCFC (data), so drivers can find their
 * hardware (for example the graphics card's framebuffer address).
 */
#include "../include/matrixos.h"

#define PCI_ADDRESS 0xCF8
#define PCI_DATA    0xCFC

static unsigned int address(int bus, int dev, int fn, int offset)
{
    return 0x80000000u | ((unsigned int)bus << 16) | ((unsigned int)dev << 11) |
           ((unsigned int)fn << 8) | ((unsigned int)offset & 0xFC);
}

unsigned int pci_read(int bus, int dev, int fn, int offset)
{
    outl(PCI_ADDRESS, address(bus, dev, fn, offset));
    return inl(PCI_DATA);
}

void pci_write(int bus, int dev, int fn, int offset, unsigned int value)
{
    outl(PCI_ADDRESS, address(bus, dev, fn, offset));
    outl(PCI_DATA, value);
}

/* Find a device by vendor and device id. 1 = found. */
int pci_find(unsigned short vendor, unsigned short device, int *bus, int *dev, int *fn)
{
    for (int b = 0; b < 8; b++)                 /* plenty for a PC or QEMU */
    {
        for (int d = 0; d < 32; d++)
        {
            for (int f = 0; f < 8; f++)
            {
                unsigned int id = pci_read(b, d, f, 0);

                if ((id & 0xFFFF) == 0xFFFF)
                {
                    if (f == 0)
                        break;                  /* no device here */
                    continue;
                }

                if ((id & 0xFFFF) == vendor && (id >> 16) == device)
                {
                    *bus = b;
                    *dev = d;
                    *fn = f;
                    return 1;
                }

                /* Only multi-function devices have functions 1..7. */
                if (f == 0 && !(pci_read(b, d, 0, 0x0C) & 0x00800000))
                    break;
            }
        }
    }

    return 0;
}

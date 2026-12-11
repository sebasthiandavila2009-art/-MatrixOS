// MatrixOS Kernel
// Version 4.9 - window snapping and Alt+Tab, MP3 music, Snake, Web tabs and CSS, USB sticks on real PCs
//
// kernel_main() sets up the hardware and services in order, then runs
// the boot splash, the login screen and the desktop. The pieces live in:
//   login.c      splash, account setup, password login
//   desktop.c    desktop, dock, sidebar, widgets, window manager
//   files.c      Files app          terminal.c      Terminal app
//   settings_app.c  Settings + Matrix Hub
//   ui.c         buttons, text fields, input events

#include "../include/ui.h"

/*
 * Something went badly wrong (a CPU exception). Show what happened
 * instead of silently rebooting or freezing.
 */
void kernel_panic(const char *message, unsigned int code)
{
    static const char hex[] = "0123456789ABCDEF";
    char address[11] = "0x00000000";

    __asm__ volatile ("cli");
    serial_write("MatrixOS stopped: ");
    serial_write(message);
    serial_write("\n");

    for (int i = 0; i < 8; i++)
        address[2 + i] = hex[(code >> (28 - i * 4)) & 0xF];

    if (gfx_backbuffer())
    {
        int cx = screen_width / 2;
        int cy = screen_height / 2;

        gfx_reset_clip();
        gfx_fill(0, 0, screen_width, screen_height, 0x2A0A12);
        gfx_text_centered(&font_title, cx, cy - 70, "MatrixOS ran into a problem", WHITE, 0);
        gfx_text_centered(&font_ui, cx, cy - 30, message, 0xFFB3BC, 0);
        gfx_text_centered(&font_mono, cx, cy, address, 0xFFB3BC, 0);
        gfx_text_centered(&font_ui, cx, cy + 50, "Restart your computer to continue.", TEXT_DIM, 0);
        cursor_hide();
        graphics_present();
    }

    for (;;)
        __asm__ volatile ("cli; hlt");
}

/*
 * A line at the bottom of the screen saying what's starting. If
 * something ever hangs while MatrixOS starts, this shows which part.
 */
static void boot_step(const char *what)
{
    int y = screen_height - 40;

    gfx_fill(0, y - 4, screen_width, 30, BLACK);
    gfx_text_centered(&font_small, screen_width / 2, y, what, 0x6C7486, 0);
    graphics_present();
}

void kernel_main(void)
{
    /*
     * Interrupts stay off until every handler is installed. The mouse
     * is set up first because it talks to the PS/2 controller by
     * polling.
     */
    serial_init();
    serial_write("MatrixOS " MATRIX_VERSION " starting\n");
    interrupts_init();
    timer_init();
    keyboard_init();
    mouse_init();
    memory_init();          /* before anything calls kmalloc */
    cpu_init();             /* our own GDT with app segments + TSS */
    paging_init();          /* memory protection for apps */

    theme_apply();          /* default colours until settings load */

    if (!graphics_init())
        kernel_panic("NO USABLE GRAPHICS MODE", 0);

    boot_step("Starting the disk...");
    ata_init();
    boot_step("Loading your files...");
    matrixfs_init();        /* loads saved files from disk */
    account_load();
    settings_load();
    graphics_apply_saved_mode();    /* the resolution picked in Settings */
    boot_step("Loading the wallpaper...");
    wallpaper_init();       /* loads the wallpaper you picked */
    theme_apply();          /* colours from the Appearance settings */
    boot_step("Finding apps...");
    apps_init();            /* find the apps on the disk */
    fpu_init();             /* floating point for apps that use it */
    boot_step("Starting sound...");
    sound_init();           /* Sound Blaster 16 or the PC speaker */
    boot_step("Starting the network...");
    net_init();             /* network card; gets an address by itself */
    webpages_install();     /* the pages the Web app opens with */
    boot_step("Starting MatrixOS...");
    keyboard_wake();        /* make sure the keyboard sends keys */

    __asm__ volatile ("sti");

    boot_splash();

    for (;;)
    {
        login();
        desktop_run();      /* returns when the user logs out */
    }
}

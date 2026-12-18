#include <stddef.h>
#include <stdint.h>

#include "Drivers/DriverState.h"
#include "Drivers/Legacy/TerminalDriver.h"
#include "Drivers/Latest/DiskFS.h"
#include "Drivers/Latest/VirtualFS.h"
#include "Drivers/Latest/Plugins.h"
#include "Drivers/Latest/FileSystem.h"
#include "Drivers/Latest/Network.h"
#include "kernel_utils.h"
#include "kernel_heap.h"
#include "shell/vsh.h"

const char* const KERNEL_PATCH_VERSION = "26.6b";
const char* const KERNEL_PATCH_LABEL = "[iX 26.6b]";

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t attributes;
    uint16_t offset_high;
} __attribute__((packed));

struct idt_pointer {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct idt_entry kernel_idt[256] __attribute__((aligned(16)));
volatile uint32_t kernel_timer_ticks;
static uint8_t kernel_keyboard_irq_active;

extern void timer_irq_stub(void);
extern void keyboard_irq_stub(void);

static inline void kernel_outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "dN"(port));
}

static inline void kernel_io_wait(void) {
    kernel_outb(0x80u, 0u);
}

static void kernel_idt_set_gate(uint8_t vector, uintptr_t handler, uint16_t code_selector) {
    kernel_idt[vector].offset_low = (uint16_t)handler;
    kernel_idt[vector].selector = code_selector;
    kernel_idt[vector].zero = 0u;
    kernel_idt[vector].attributes = 0x8Eu;
    kernel_idt[vector].offset_high = (uint16_t)(handler >> 16);
}

static void kernel_timer_initialize(void) {
    __asm__ volatile ("cli");

    struct idt_pointer idt = {
        (uint16_t)(sizeof(kernel_idt) - 1u),
        (uint32_t)(uintptr_t)kernel_idt
    };
    uint16_t code_selector;
    __asm__ volatile ("mov %%cs, %0" : "=r"(code_selector));
    for (size_t i = 0; i < (sizeof(kernel_idt) / sizeof(kernel_idt[0])); i++) {
        kernel_idt[i] = (struct idt_entry){0};
    }
    kernel_idt_set_gate(0x20u, (uintptr_t)timer_irq_stub, code_selector);
    kernel_idt_set_gate(0x21u, (uintptr_t)keyboard_irq_stub, code_selector);
    __asm__ volatile ("lidt %0" : : "m"(idt) : "memory");

    kernel_outb(0x21u, 0xFFu);
    kernel_outb(0xA1u, 0xFFu);
    kernel_outb(0x20u, 0x11u);
    kernel_io_wait();
    kernel_outb(0xA0u, 0x11u);
    kernel_io_wait();
    kernel_outb(0x21u, 0x20u);
    kernel_io_wait();
    kernel_outb(0xA1u, 0x28u);
    kernel_io_wait();
    kernel_outb(0x21u, 0x04u);
    kernel_io_wait();
    kernel_outb(0xA1u, 0x02u);
    kernel_io_wait();
    kernel_outb(0x21u, 0x01u);
    kernel_io_wait();
    kernel_outb(0xA1u, 0x01u);
    kernel_io_wait();
    kernel_keyboard_irq_active = keyboard_irq_enable();
    uint8_t master_mask = kernel_keyboard_irq_active ? 0xFCu : 0xFEu;
    kernel_outb(0x21u, master_mask);
    kernel_outb(0xA1u, 0xFFu);

    uint16_t divisor = (uint16_t)(1193182u / 1000u);
    kernel_outb(0x43u, 0x36u);
    kernel_outb(0x40u, (uint8_t)divisor);
    kernel_outb(0x40u, (uint8_t)(divisor >> 8));
    kernel_timer_ticks = 0u;
    __asm__ volatile ("sti");
}

void timer_irq_handler(void) {
    kernel_timer_ticks++;
    kernel_outb(0x20u, 0x20u);
}

static void print_driver_statuses(void) {
    for (size_t i = 0; i < driver_status_count; i++) {
        terminal_write("- ");
        terminal_write(driver_statuses[i].name);
        terminal_write(" @ ");
        terminal_write_hex(driver_statuses[i].io_base);
        terminal_write(": ");
        terminal_write(driver_statuses[i].ready ? "ready" : "unavailable (skipped)");
        terminal_putchar('\n');
    }

    if (driver_status_overflowed) {
        terminal_write("- Warning: driver list truncated due to capacity limit.\n");
    }
}

static void print_boot_info(uint32_t magic, const struct multiboot_info* mbi) {
    terminal_write("Multiboot magic: ");
    terminal_write_hex(magic);
    terminal_putchar('\n');

    if (magic == MULTIBOOT2_BOOTLOADER_MAGIC) {
        terminal_write("Multiboot2 info @ ");
        terminal_write_hex((uint32_t)(uintptr_t)mbi);
        terminal_putchar('\n');

        if (boot_mb2_mem_available) {
            terminal_write("Lower memory (KB): ");
            terminal_write_uint(boot_mb2_mem_lower);
            terminal_putchar('\n');
            terminal_write("Upper memory (KB): ");
            terminal_write_uint(boot_mb2_mem_upper);
            terminal_putchar('\n');
        } else {
            terminal_write("Memory fields unavailable.\n");
        }
    } else if (magic != MULTIBOOT1_BOOTLOADER_MAGIC) {
        terminal_write("Invalid Multiboot magic.\n");
        return;
    } else {
        terminal_write("Multiboot info @ ");
        terminal_write_hex((uint32_t)(uintptr_t)mbi);
        terminal_putchar('\n');

        if ((mbi->flags & (1u << 0)) != 0) {
            terminal_write("Lower memory (KB): ");
            terminal_write_uint(mbi->mem_lower);
            terminal_putchar('\n');
            terminal_write("Upper memory (KB): ");
            terminal_write_uint(mbi->mem_upper);
            terminal_putchar('\n');
        } else {
            terminal_write("Memory fields unavailable.\n");
        }
    }

    if (framebuffer_video_enabled) {
        terminal_write("Video driver: framebuffer ");
        terminal_write_uint(framebuffer_width);
        terminal_write("x");
        terminal_write_uint(framebuffer_height);
        terminal_write("x");
        terminal_write_uint(framebuffer_bpp);
        terminal_putchar('\n');
    } else if (framebuffer_reject_non_32bpp) {
        terminal_write("Video driver: unsupported pixel format; using VGA text / serial fallback\n");
    } else if (framebuffer_reject_reason != FB_REJECT_NONE) {
        terminal_write("Video driver: framebuffer unavailable (reason ");
        terminal_write_uint(framebuffer_reject_reason);
        terminal_write("); using VGA text / serial fallback\n");
    } else {
        terminal_write("Video driver: VGA text / serial fallback\n");
    }
    if (!mouse_is_available()) {
        terminal_write("Mouse input unavailable. Command 'mouse' will not work.\n");
    }
    if (!ps2_keyboard_available) {
        terminal_write("Keyboard input unavailable. Use serial port for input instead.\n");
    }

}

void kernel_main(uint32_t magic, uint32_t multiboot_info_addr) {
    const struct multiboot_info* mbi = (const struct multiboot_info*)(uintptr_t)multiboot_info_addr;

    boot_mbi = (magic == MULTIBOOT1_BOOTLOADER_MAGIC) ? mbi : 0;
    kernel_poll_ticks = 0;
    kernel_timer_ticks = 0u;

    serial_try_initialize();
    video_try_initialize(magic, multiboot_info_addr);
    terminal_initialize();

    terminal_write("iX\n");
    terminal_write(KERNEL_PATCH_LABEL);
    terminal_putchar('\n');
    terminal_write("A minimal, custom kernel built by RingDev.\n");
    terminal_write("Probing drivers...\n");
    detect_drivers();
    if (network_register_driver() != 0) {
        terminal_write("network: Ethernet driver registration failed.\n");
    }
    print_driver_statuses();
    print_boot_info(magic, mbi);
    if (filesystem_init() != 0) {
        terminal_write("Filesystem initialization failed.\n");
        return;
    }
    kheap_init();
    if (plugins_init() != 0) {
        terminal_write("Plugin subsystem initialization failed.\n");
    }
    terminal_write("HDD storage is opt-in: use a dedicated MBR type 0xDA partition; RAM VFS remains the default.\n");

    kernel_timer_initialize();
    terminal_write(kernel_keyboard_irq_active ?
        "Keyboard input mode: IRQ1 buffered.\n" :
        "Keyboard input mode: polling fallback.\n");
    diskfs_init();
    if (network_init() != 0) {
        terminal_write("network: automatic Ethernet DHCP configuration could not start.\n");
    }
    vsh_start(magic, mbi);
}

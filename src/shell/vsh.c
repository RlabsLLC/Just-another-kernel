#include <stddef.h>
#include <stdint.h>

#include "Drivers/DriverState.h"
#include "Drivers/Legacy/TerminalDriver.h"
#include "Drivers/Latest/DiskFS.h"
#include "Drivers/Latest/Plugins.h"
#include "Drivers/Latest/Network.h"
#include "graphics/gui.h"
#include "kernel/kernel_heap.h"
#include "kernel/kernel_utils.h"
#include "Drivers/Latest/FileSystem.h"
#include "vsh.h"
#include "kernel/scheduler.h"

extern const char* const KERNEL_PATCH_VERSION;
extern const char* const KERNEL_PATCH_LABEL;

static uint8_t keyboard_shift_held;
static uint8_t keyboard_extended_prefix;
static uint8_t keyboard_overflow_reported;
static uint8_t mouse_render_enabled;
static uint8_t gui_demo_active;
static uint8_t network_gui_active;
static uint8_t network_gui_left_down;
static const char* network_gui_displayed_state;
static int32_t mouse_cursor_x;
static int32_t mouse_cursor_y;
static char command_buffer[256];
static size_t command_length;

static void vsh_command_network_gui(void);
static void vsh_network_gui_close(void);

static const int8_t MOUSE_CURSOR_SHAPE[][2] = {
    {0, 0}, {1, 0},
    {0, 1}, {1, 1}, {2, 1}, 
    {0, 2}, {1, 2}, {2, 2}, {3, 2},
    {0, 3}, {1, 3}, {2, 3}, {3, 3}, {4, 3}, 
    {0, 4}, {1, 4}, {2, 4}, {3, 4}, {4, 4}, {5, 4},
    {0, 5}, {1, 5}, {2, 5}, {3, 5}, {4, 5}, {5, 5}, {6, 5}, 
    {0, 6}, {1, 6}, {2, 6}, {3, 6}, {4, 6}, {5, 6}, {6, 6}, {7, 6},
    {0, 7}, {1, 7}, {2, 7}, {3, 7}, {4, 7}, {5, 7}, {6, 7}, {7, 7}, {8, 7},
    {0, 8}, {1, 8}, {2, 8}, {3, 8}, {4, 8}, {5, 8}, {6, 8}, {7, 8}, {8, 8}, {9, 8},
    {0, 9}, {1, 9}, {2, 9}, {3, 9}, {4, 9}, {5, 9}, {6, 9}, {7, 9}, {8, 9}, {9, 9},
    {0, 10}, {1, 10}, {2, 10}, {3, 10}, {4, 10}, {5, 10},
    {0, 11}, {1, 11}, {2, 11}, {3, 11}, {4, 11}, {5, 11}, 
    {0, 12}, {1, 12}, {2, 12}, {3, 12}, {4, 12}, {5, 12}, {6, 12}, 
    {0, 13}, {1, 13}, {2, 13},          {4, 13}, {5, 13}, {6, 13}, 
    {0, 14}, {1, 14},                            {5, 14}, {6, 14}, {7, 14}, 
    {0, 15},                                     {5, 15}, {6, 15}, {7, 15}, 
    {0, 16},                                              {6, 16}, {7, 16}, {8, 16},
                                                          {6, 17}, {7, 17}, {8, 17}, {9, 17},
                                                                   {7, 18}, {8, 18}, {9, 18},
                                                                   {7, 19}, {8, 19}, {9, 19},
                                                                            {8, 20}
};

static uint32_t mouse_cursor_saved[sizeof(MOUSE_CURSOR_SHAPE) / sizeof(MOUSE_CURSOR_SHAPE[0])];
static uint8_t mouse_cursor_saved_valid;

static void vsh_mouse_cursor_plot(int32_t base_x, int32_t base_y, uint8_t draw) {
    if (!framebuffer_video_enabled || framebuffer_width == 0 || framebuffer_height == 0) {
        return;
    }

    for (size_t i = 0; i < (sizeof(MOUSE_CURSOR_SHAPE) / sizeof(MOUSE_CURSOR_SHAPE[0])); i++) {
        int32_t x = base_x + (int32_t)MOUSE_CURSOR_SHAPE[i][0];
        int32_t y = base_y + (int32_t)MOUSE_CURSOR_SHAPE[i][1];
        if (x < 0 || y < 0 || x >= (int32_t)framebuffer_width || y >= (int32_t)framebuffer_height) {
            continue;
        }

        if (draw) {
            if (terminal_read_pixel((uint32_t)x, (uint32_t)y, &mouse_cursor_saved[i]) == 0) {
                (void)terminal_draw_dot((uint32_t)x, (uint32_t)y);
            }
        } else if (mouse_cursor_saved_valid) {
            (void)terminal_write_pixel((uint32_t)x, (uint32_t)y, mouse_cursor_saved[i]);
        }
    }
    mouse_cursor_saved_valid = draw ? 1u : 0u;
}

static void vsh_prompt(void) {
    terminal_write("vsh> ");
}

static void vsh_restart_state(void) {
    command_length = 0;
    keyboard_shift_held = 0;
    keyboard_extended_prefix = 0;
    keyboard_overflow_reported = 0;
    mouse_render_enabled = 0;
    gui_demo_active = 0;
    network_gui_active = 0;
    network_gui_left_down = 0;
    network_gui_displayed_state = 0;
    mouse_cursor_x = 0;
    mouse_cursor_y = 0;
}

static void vsh_command_drivers(void) {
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

static void vsh_command_pci(void) {
    terminal_write("PCI functions detected: ");
    terminal_write_uint(pci_devices_detected);
    terminal_putchar('\n');
    for (size_t i = 0; i < pci_device_count; i++) {
        const struct pci_device_info* device = &pci_devices[i];
        terminal_write("bus ");
        terminal_write_uint(device->bus);
        terminal_write(", device ");
        terminal_write_uint(device->device);
        terminal_write(", function ");
        terminal_write_uint(device->function);
        terminal_write(": vendor ");
        terminal_write_hex(device->vendor_id);
        terminal_write(", device ");
        terminal_write_hex(device->device_id);
        terminal_write(", class ");
        terminal_write_hex(device->class_code);
        terminal_write("/");
        terminal_write_hex(device->subclass);
        terminal_putchar('\n');
    }
    if (pci_devices_detected > pci_device_count) {
        terminal_write("PCI list truncated; no devices were initialized.\n");
    } else if (pci_devices_detected == 0u) {
        terminal_write("No PCI functions found; no devices were initialized.\n");
    } else {
        terminal_write("Detection only; no devices were initialized.\n");
    }
}

static void vsh_command_palette(void) {
    uint8_t original_fg = terminal_get_fg_color();
    uint8_t original_bg = terminal_get_bg_color();

    for (uint8_t i = 0; i < 16; i++) {
        terminal_set_color(i, original_bg);
        terminal_write_uint(i);
        terminal_write(": ");
        terminal_write(terminal_color_name(i));
        terminal_putchar('\n');
    }

    terminal_set_color(original_fg, original_bg);
}

static void vsh_command_uname(void) {
    terminal_write("iX ");
    terminal_write(KERNEL_PATCH_VERSION);
    terminal_write(" ");
    terminal_write(KERNEL_PATCH_LABEL);
    terminal_putchar('\n');
}

static const char* vsh_skip_spaces(const char* text) {
    while (*text == ' ') {
        text++;
    }
    return text;
}

static void vsh_command_diskfs(const char* args) {
    args = vsh_skip_spaces(args);
    if (kernel_streq(args, "info")) {
        diskfs_print_info();
    } else if (kernel_streq(args, "probe")) {
        if (diskfs_probe() == 0) {
            terminal_write("iX HDD partition found; no sectors were changed.\n");
        } else {
            terminal_write("No supported iX HDD partition found; no sectors were changed.\n");
        }
    } else if (kernel_streq(args, "mount")) {
        if (diskfs_mount() == 0) {
            terminal_write("diskfs: mounted persistent HDD snapshot\n");
        } else {
            terminal_write("diskfs: mount failed; RAM VFS was left unchanged\n");
        }
    } else if (kernel_streq(args, "format iX")) {
        terminal_write("diskfs: explicitly formatting the dedicated iX partition\n");
        if (diskfs_format("iX") != 0) {
            terminal_write("diskfs: format failed or mirror write failed\n");
        } else {
            terminal_write("diskfs: formatted; use 'diskfs sync' to save later changes\n");
        }
    } else if (kernel_streq(args, "sync")) {
        if (diskfs_sync() != 0) {
            terminal_write("diskfs: sync failed; the previous valid generation is preserved\n");
        } else {
            terminal_write("diskfs: snapshot saved to HDD\n");
        }
    } else {
        terminal_write("usage: diskfs info|probe|mount|format iX|sync\n");
    }
}

static void vsh_command_network(const char* args) {
    args = vsh_skip_spaces(args);
    if (*args == '\0' || kernel_streq(args, "-h")) {
        terminal_write("Usage: network -h | -GUI | -L | -C Ethernet [-p password]\n");
        terminal_write("Ethernet connects automatically using DHCP; wired connections do not need a password.\n");
        terminal_write("Wi-Fi scanning and authentication need a wireless driver and are not supported.\n");
    } else if (kernel_streq(args, "-L")) {
        network_print_list();
    } else if (kernel_streq(args, "-GUI")) {
        vsh_command_network_gui();
    } else if (kernel_starts_with(args, "-C Ethernet -p ")) {
        int result = network_connect("Ethernet", args + 15);
        if (result == NETWORK_CONNECT_PASSWORD_UNSUPPORTED) {
            terminal_write("network: wired Ethernet does not use a password; omit -p\n");
        } else if (result == NETWORK_CONNECT_NO_ADAPTER) {
            terminal_write("network: no supported RTL8139 Ethernet adapter detected\n");
        } else if (result == NETWORK_CONNECT_OK) {
            terminal_write("network: requesting an Ethernet DHCP lease\n");
        } else if (result != NETWORK_CONNECT_OK) {
            terminal_write("network: could not start the Ethernet connection\n");
        }
    } else if (kernel_streq(args, "-C Ethernet")) {
        int result = network_connect("Ethernet", 0);
        if (result == NETWORK_CONNECT_OK) {
            terminal_write("network: requesting an Ethernet DHCP lease\n");
        } else if (result == NETWORK_CONNECT_NO_ADAPTER) {
            terminal_write("network: no supported RTL8139 Ethernet adapter detected\n");
        } else {
            terminal_write("network: could not start the Ethernet connection\n");
        }
    } else if (kernel_starts_with(args, "-C ")) {
        terminal_write("network: only Ethernet is supported; Wi-Fi networks require a wireless driver\n");
    } else {
        terminal_write("network: unknown option; use 'network -h'\n");
    }
}

static void vsh_command_color(const char* args) {
    char fg_text[32];
    char bg_text[32];
    size_t fg_len = 0;
    size_t bg_len = 0;
    const char* cursor = vsh_skip_spaces(args);

    while (*cursor != '\0' && *cursor != ' ' && fg_len + 1 < sizeof(fg_text)) {
        fg_text[fg_len++] = *cursor++;
    }
    fg_text[fg_len] = '\0';

    cursor = vsh_skip_spaces(cursor);
    while (*cursor != '\0' && *cursor != ' ' && bg_len + 1 < sizeof(bg_text)) {
        bg_text[bg_len++] = *cursor++;
    }
    bg_text[bg_len] = '\0';

    if (fg_len == 0) {
        terminal_write("usage: color <fg> [bg]\n");
        return;
    }

    int fg = terminal_parse_color(fg_text);
    int bg = (bg_len == 0) ? terminal_get_bg_color() : terminal_parse_color(bg_text);
    if (fg < 0 || bg < 0) {
        terminal_write("invalid color. use palette for supported names/indices\n");
        return;
    }

    terminal_set_color((uint8_t)fg, (uint8_t)bg);
    terminal_write("Color set: fg=");
    terminal_write(terminal_color_name((uint8_t)fg));
    terminal_write(", bg=");
    terminal_write(terminal_color_name((uint8_t)bg));
    terminal_putchar('\n');
}

static void vsh_command_stat(const char* name) {
    int index = filesystem_lookup(name);
    if (index < 0) {
        terminal_write("not found: ");
        terminal_write(name);
        terminal_putchar('\n');
        return;
    }

    const struct fs_node* node = filesystem_get_node(index);
    if (node == 0) {
        terminal_write("not found: ");
        terminal_write(name);
        terminal_putchar('\n');
        return;
    }

    terminal_write("name: ");
    terminal_write(node->name);
    terminal_putchar('\n');
    terminal_write("type: ");
    terminal_write(filesystem_node_type_name(node->type));
    terminal_putchar('\n');

    if (node->type != FILESYSTEM_NODE_DIR) {
        terminal_write("size: ");
        terminal_write_uint((uint32_t)node->content_length);
        terminal_write(" bytes\n");
    }
}

static void vsh_command_write(const char* args) {
    char name[FS_NAME_CAPACITY];
    size_t name_len = 0;
    const char* cursor = vsh_skip_spaces(args);

    while (*cursor != '\0' && *cursor != ' ' && name_len + 1 < sizeof(name)) {
        name[name_len++] = *cursor++;
    }
    name[name_len] = '\0';

    cursor = vsh_skip_spaces(cursor);
    if (name_len == 0 || *cursor == '\0') {
        terminal_write("usage: write <path> <text>\n");
        return;
    }

    int index = filesystem_lookup(name);
    if (index < 0) {
        terminal_write("not found: ");
        terminal_write(name);
        terminal_putchar('\n');
        return;
    }

    const struct fs_node* node = filesystem_get_node(index);
    if (node == 0 || node->type == FILESYSTEM_NODE_DIR) {
        terminal_write("cannot write to folder: ");
        terminal_write(name);
        terminal_putchar('\n');
        return;
    }

    (void)filesystem_write(name, cursor);

    terminal_write("updated: ");
    terminal_write(name);
    terminal_putchar('\n');
}

static int vsh_parse_u32(const char** cursor, uint32_t* value_out) {
    uint32_t value = 0;
    uint8_t saw_digit = 0;
    while (**cursor >= '0' && **cursor <= '9') {
        saw_digit = 1;
        value = (value * 10u) + (uint32_t)(**cursor - '0');
        (*cursor)++;
    }
    if (!saw_digit) {
        return -1;
    }
    *value_out = value;
    return 0;
}

static void vsh_command_draw_dot(const char* args) {
    const char* cursor = vsh_skip_spaces(args);
    uint32_t x = 0;
    uint32_t y = 0;

    if (vsh_parse_u32(&cursor, &x) != 0 || *cursor != ',') {
        terminal_write("usage: draw-dot x,y\n");
        return;
    }
    cursor++;
    if (vsh_parse_u32(&cursor, &y) != 0 || *vsh_skip_spaces(cursor) != '\0') {
        terminal_write("usage: draw-dot x,y\n");
        return;
    }

    if (terminal_draw_dot(x, y) != 0) {
        terminal_write("draw-dot failed: framebuffer unavailable or out of range\n");
        return;
    }
}

static void vsh_command_mouse_on(void) {
    if (!mouse_is_available()) {
        terminal_write("mouse unavailable\n");
        return;
    }
    if (!framebuffer_video_enabled) {
        terminal_write("mouse rendering requires framebuffer video\n");
        return;
    }

    mouse_cursor_x = (int32_t)(framebuffer_width / 2u);
    mouse_cursor_y = (int32_t)(framebuffer_height / 2u);
    mouse_render_enabled = 1u;
    vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 1u);
    terminal_write("mouse rendering enabled\n");
}

static void vsh_command_mouse_off(void) {
    if (mouse_render_enabled) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);
    }
    mouse_render_enabled = 0u;
    terminal_write("mouse rendering disabled\n");
}

static int32_t vsh_clamp_i32(int32_t value, int32_t min_value, int32_t max_value) {
    if (value < min_value) {
        return min_value;
    }
    if (value > max_value) {
        return max_value;
    }
    return value;
}

static int vsh_network_gui_render(void) {
    const uint32_t width = 440u;
    const uint32_t height = 230u;
    if (!framebuffer_video_enabled || framebuffer_width < width + 20u ||
        framebuffer_height < height + 20u) {
        return -1;
    }

    uint32_t x = (framebuffer_width - width) / 2u;
    uint32_t y = (framebuffer_height - height) / 2u;
    if (terminal_fill_rect(0u, 0u, framebuffer_width, framebuffer_height,
                           0x18324Au) != 0 ||
        gui_draw_window(x, y, width, height, "iX Network Manager") != 0 ||
        gui_draw_label(x + 20u, y + 38u, "Available wired interface:") != 0 ||
        gui_draw_label(x + 20u, y + 62u,
                       network_has_ethernet() ? "Ethernet (RTL8139)" :
                           "No supported Ethernet adapter") != 0 ||
        gui_draw_label(x + 20u, y + 88u, "Connection state:") != 0 ||
        gui_draw_label(x + 20u, y + 112u, network_connection_state_name()) != 0 ||
        gui_draw_label(x + 20u, y + 138u,
                       mouse_is_available() ? "Click Connect or press Escape to close." :
                           "Mouse unavailable; press Escape to close.") != 0 ||
        gui_draw_button(x + 20u, y + 174u, 180u, 34u, "Connect Ethernet") != 0 ||
        gui_draw_button(x + 270u, y + 174u, 120u, 34u, "Close") != 0) {
        return -1;
    }
    network_gui_displayed_state = network_connection_state_name();
    return 0;
}

static void vsh_network_gui_refresh(void) {
    if (!network_gui_active ||
        network_gui_displayed_state == network_connection_state_name()) {
        return;
    }

    if (mouse_render_enabled) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);
    }
    if (vsh_network_gui_render() != 0) {
        vsh_network_gui_close();
        return;
    }
    if (mouse_render_enabled) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 1u);
    }
}

static void vsh_network_gui_close(void) {
    if (mouse_render_enabled) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);
    }
    network_gui_active = 0u;
    network_gui_left_down = 0u;
    network_gui_displayed_state = 0;
    mouse_render_enabled = 0u;
    terminal_clear_screen();
    terminal_write("Network window closed.\n");
    vsh_prompt();
}

static void vsh_command_network_gui(void) {
    if (!framebuffer_video_enabled || framebuffer_width < 460u ||
        framebuffer_height < 250u) {
        terminal_write("network: GUI requires a framebuffer at least 460x250\n");
        return;
    }

    if (mouse_render_enabled) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);
    }
    gui_stop();
    gui_demo_active = 0u;
    network_gui_active = 1u;
    network_gui_left_down = 0u;
    terminal_clear_screen();
    if (vsh_network_gui_render() != 0) {
        network_gui_active = 0u;
        terminal_clear_screen();
        terminal_write("network: could not draw the manager window\n");
        return;
    }
    if (mouse_is_available()) {
        mouse_render_enabled = 1u;
        mouse_cursor_x = (int32_t)(framebuffer_width / 2u);
        mouse_cursor_y = (int32_t)(framebuffer_height / 2u);
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 1u);
    } else {
        mouse_render_enabled = 0u;
    }
}

static void vsh_mouse_render_tick(void) {
    if (!mouse_render_enabled || !framebuffer_video_enabled || framebuffer_width == 0 || framebuffer_height == 0) {
        return;
    }

    int8_t dx = 0;
    int8_t dy = 0;
    uint8_t buttons = 0;
    while (mouse_poll_packet(&dx, &dy, &buttons)) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);

        int32_t max_x = (int32_t)framebuffer_width - 1;
        int32_t max_y = (int32_t)framebuffer_height - 1;
        mouse_cursor_x = vsh_clamp_i32(mouse_cursor_x + (int32_t)dx, 0, max_x);
        mouse_cursor_y = vsh_clamp_i32(mouse_cursor_y - (int32_t)dy, 0, max_y);

        if (gui_demo_active && gui_process_mouse(mouse_cursor_x, mouse_cursor_y, buttons) != 0) {
            gui_stop();
            gui_demo_active = 0u;
            mouse_render_enabled = 0u;
            terminal_clear_screen();
            terminal_write("GUI update failed\n");
            vsh_prompt();
            return;
        }
        if (network_gui_active) {
            uint8_t left_down = (buttons & 0x01u) != 0u;
            uint8_t left_pressed = left_down && !network_gui_left_down;
            network_gui_left_down = left_down;
            uint32_t x = (framebuffer_width - 440u) / 2u;
            uint32_t y = (framebuffer_height - 230u) / 2u;
            if (left_pressed && mouse_cursor_x >= (int32_t)(x + 20u) &&
                mouse_cursor_x < (int32_t)(x + 200u) &&
                mouse_cursor_y >= (int32_t)(y + 174u) &&
                mouse_cursor_y < (int32_t)(y + 208u)) {
                (void)network_connect("Ethernet", 0);
                if (vsh_network_gui_render() != 0) {
                    vsh_network_gui_close();
                    return;
                }
            } else if (left_pressed && mouse_cursor_x >= (int32_t)(x + 270u) &&
                       mouse_cursor_x < (int32_t)(x + 390u) &&
                       mouse_cursor_y >= (int32_t)(y + 174u) &&
                       mouse_cursor_y < (int32_t)(y + 208u)) {
                vsh_network_gui_close();
                return;
            }
        }
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 1u);
    }
}

static void vsh_command_help(void) {
    terminal_write("Commands: help, clear, echo <text>, drivers, pci, plugins, plugin <path>, network [-h|-GUI|-L|-C Ethernet [-p password]], diskfs info|probe|mount|format iX|sync, version, about, uname, mem, heap, video, gui-demo, serial, uptime, halt, reboot, color <fg> [bg], palette, draw-dot x,y, mouse on, mouse off, ls [path], cat <path>, stat <path>, touch <path>, mkdir <path>, write <path> <text>, rm <path>, mk -fs <path>, restart\n");
}

static void vsh_command_about(void) {
    terminal_write("vSH: custom command shell for the kernel\n");
    terminal_write("Patch: ");
    terminal_write(KERNEL_PATCH_LABEL);
    terminal_putchar('\n');
}

static void vsh_command_mem(void) {
    if (boot_mbi != 0 && (boot_mbi->flags & (1u << 0)) != 0) {
        terminal_write("Lower memory (KB): ");
        terminal_write_uint(boot_mbi->mem_lower);
        terminal_putchar('\n');
        terminal_write("Upper memory (KB): ");
        terminal_write_uint(boot_mbi->mem_upper);
        terminal_putchar('\n');
        return;
    }

    if (boot_mb2_mem_available) {
        terminal_write("Lower memory (KB): ");
        terminal_write_uint(boot_mb2_mem_lower);
        terminal_putchar('\n');
        terminal_write("Upper memory (KB): ");
        terminal_write_uint(boot_mb2_mem_upper);
        terminal_putchar('\n');
        return;
    }

    if (boot_mbi == 0) {
        terminal_write("Memory info unavailable from bootloader.\n");
        return;
    }

    if ((boot_mbi->flags & (1u << 0)) == 0) {
        terminal_write("Memory info unavailable from Multiboot.\n");
        return;
    }
}

static void vsh_command_heap(void) {
    terminal_write("Kernel heap capacity: ");
    terminal_write_uint((uint32_t)kheap_capacity());
    terminal_write(" bytes; free: ");
    terminal_write_uint((uint32_t)kheap_free_bytes());
    terminal_write(" bytes\n");
}

static void vsh_command_plugins(void) {
    int node_indexes[FS_NODE_CAPACITY];
    size_t count = plugins_list(node_indexes, FS_NODE_CAPACITY);
    if (count == 0) {
        terminal_write("No plugins registered.\n");
        return;
    }
    for (size_t i = 0; i < count && i < FS_NODE_CAPACITY; i++) {
        const struct fs_node* node = filesystem_get_node(node_indexes[i]);
        if (node != 0) {
            terminal_write("- ");
            terminal_write(node->name);
            terminal_putchar('\n');
        }
    }
}

static void vsh_command_video(void) {
    if (framebuffer_video_enabled) {
        terminal_write("Video: framebuffer ");
        terminal_write_uint(framebuffer_width);
        terminal_write("x");
        terminal_write_uint(framebuffer_height);
        terminal_write("x");
        terminal_write_uint(framebuffer_bpp);
        terminal_putchar('\n');
        return;
    }

    if (framebuffer_reject_non_32bpp) {
        terminal_write("Video: unsupported pixel format, using VGA text/serial fallback\n");
        return;
    }

    if (framebuffer_reject_reason != FB_REJECT_NONE) {
        terminal_write("Video: framebuffer unavailable (reason ");
        terminal_write_uint(framebuffer_reject_reason);
        terminal_write("), using VGA text/serial fallback\n");
        return;
    }

    if (terminal_vga_enabled) {
        terminal_write("Video: VGA text mode\n");
        return;
    }

    terminal_write("Video: serial console fallback\n");
}

static void vsh_command_gui_demo(void) {
    uint8_t cursor_was_enabled = mouse_render_enabled;
    if (cursor_was_enabled) {
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);
    }
    terminal_clear_screen();
    if (gui_draw_demo() != 0) {
        terminal_write("GUI demo unavailable: framebuffer must be at least 240x180\n");
        mouse_render_enabled = 0u;
        gui_demo_active = 0u;
        return;
    }
    gui_demo_active = 1u;
    if (mouse_is_available()) {
        if (!cursor_was_enabled) {
            mouse_cursor_x = (int32_t)(framebuffer_width / 2u);
            mouse_cursor_y = (int32_t)(framebuffer_height / 2u);
        }
        mouse_render_enabled = 1u;
        vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 1u);
    } else {
        mouse_render_enabled = 0u;
    }
}

static void vsh_command_serial(void) {
    terminal_write("Serial COM1: ");
    terminal_write(serial_console_enabled ? "enabled" : "disabled");
    terminal_putchar('\n');
}

static void vsh_command_uptime(void) {
    terminal_write("Kernel timer ticks (1 kHz): ");
    terminal_write_uint(kernel_timer_ticks);
    terminal_putchar('\n');
}

static void vsh_command_halt(void) {
    terminal_write("CPU halted. Reset/Restart to continue.\n");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

static void vsh_command_reboot(void) {
    terminal_write("Rebooting...\n");

    platform_request_reboot();
    terminal_write("Reboot command sent (controller may ignore in some VMs).\n");
}

static void vsh_command_clear(void) {
    terminal_clear_screen();
}

static void vsh_execute_command(void) {
    command_buffer[command_length] = '\0';

    if (command_length == 0) {
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "help")) {
        vsh_command_help();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "clear")) {
        vsh_command_clear();
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "echo ")) {
        terminal_write(command_buffer + 5);
        terminal_putchar('\n');
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "drivers")) {
        vsh_command_drivers();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "diskfs") || kernel_starts_with(command_buffer, "diskfs ")) {
        vsh_command_diskfs(command_buffer + 6);
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "network") || kernel_starts_with(command_buffer, "network ")) {
        vsh_command_network(command_buffer + 7);
        if (!network_gui_active) {
            vsh_prompt();
        }
        return;
    }

    if (kernel_streq(command_buffer, "pci")) {
        vsh_command_pci();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "version")) {
        terminal_write("Version ");
        terminal_write(KERNEL_PATCH_VERSION);
        terminal_write(" ");
        terminal_write(KERNEL_PATCH_LABEL);
        terminal_putchar('\n');
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "about")) {
        vsh_command_about();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "uname")) {
        vsh_command_uname();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "mem")) {
        vsh_command_mem();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "heap")) {
        vsh_command_heap();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "video")) {
        vsh_command_video();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "gui-demo")) {
        vsh_command_gui_demo();
        if (!gui_demo_active) {
            vsh_prompt();
        }
        return;
    }

    if (kernel_streq(command_buffer, "serial")) {
        vsh_command_serial();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "uptime")) {
        vsh_command_uptime();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "halt")) {
        vsh_command_halt();
        return;
    }

    if (kernel_streq(command_buffer, "reboot")) {
        vsh_command_reboot();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "palette")) {
        vsh_command_palette();
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "color ")) {
        vsh_command_color(command_buffer + 6);
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "draw-dot ")) {
        vsh_command_draw_dot(command_buffer + 9);
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "mouse on")) {
        vsh_command_mouse_on();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "mouse off")) {
        vsh_command_mouse_off();
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "ls")) {
        const char* path = vsh_skip_spaces(command_buffer + 2);
        if (*path == '\0') {
            path = "/";
        }
        int node_indexes[FS_NODE_CAPACITY];
        size_t count = filesystem_list_children(path, node_indexes, FS_NODE_CAPACITY);
        if (count == 0) {
            terminal_write("No virtual entries.\n");
        } else {
            for (size_t i = 0; i < count && i < FS_NODE_CAPACITY; i++) {
                const struct fs_node* node = filesystem_get_node(node_indexes[i]);
                if (node == 0) {
                    continue;
                }
                terminal_write(node->type == FILESYSTEM_NODE_DIR ? "[fs] " : (node->type == FILESYSTEM_NODE_EXECUTABLE ? "[rt] " : "[fl] "));
                terminal_write(node->name);
                terminal_putchar('\n');
            }
        }
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "cat ")) {
        const char* path = vsh_skip_spaces(command_buffer + 4);
        const char* content = filesystem_read(path);
        if (content == 0) {
            terminal_write("not found: ");
            terminal_write(path);
            terminal_putchar('\n');
        } else {
            terminal_write(content);
            terminal_putchar('\n');
        }
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "stat ")) {
        vsh_command_stat(vsh_skip_spaces(command_buffer + 5));
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "touch ")) {
        const char* path = vsh_skip_spaces(command_buffer + 6);
        (void)filesystem_create_file(path);
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "mkdir ")) {
        const char* path = vsh_skip_spaces(command_buffer + 6);
        (void)filesystem_create_dir(path);
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "write ")) {
        vsh_command_write(command_buffer + 6);
        vsh_prompt();
        return;
    }
    
    if (kernel_starts_with(command_buffer, "mk -fs ")) {
        //const char* path = vsh_skip_spaces(command_buffer + 7);
        //(void)filesystem_create_dir(path);
        terminal_write("mk -fs is disabled; use diskfs for the experimental HDD snapshot.\n");
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "rm -fs")) {
        terminal_write("storage drivers are disabled right now\n");
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "rm ")) {
        const char* path = vsh_skip_spaces(command_buffer + 3);
        if (filesystem_remove(path) != 0) {
            terminal_write("not found: ");
            terminal_write(path);
            terminal_putchar('\n');
        } else {
            terminal_write("removed: ");
            terminal_write(path);
            terminal_putchar('\n');
        }
        vsh_prompt();
        return;
    }

    if (kernel_starts_with(command_buffer, "plugin ")) {
        const char* path = vsh_skip_spaces(command_buffer + 7);
        if (*path == '\0' || plugin_run_path(path) != 0) {
            terminal_write("plugin execution failed\n");
        }
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "plugins")) {
        vsh_command_plugins();
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "fs")) {
        terminal_write("storage drivers are disabled\n");
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "fs sync")) {
        terminal_write("storage drivers are disabled\n");
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "fs flash")) {
        terminal_write("storage drivers are disabled\n");
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "fs info")) {
        terminal_write("storage drivers are disabled\n");
        vsh_prompt();
        return;
    }

    if (kernel_streq(command_buffer, "restart")) {
        vsh_command_clear();
        terminal_write("vSH restarted.\n");
        vsh_prompt();
        return;
    }

    terminal_write("Unknown command: ");
    terminal_write(command_buffer);
    terminal_putchar('\n');
    vsh_prompt();
}

static void vsh_handle_char(char c) {
    if (network_gui_active) {
        return;
    }

    if (c == '\n') {
        terminal_putchar('\n');
        vsh_execute_command();
        command_length = 0;
        return;
    }

    if (c == '\b') {
        if (command_length == 0) {
            return;
        }
        command_length--;
        terminal_write("\b \b");
        return;
    }

    if (c < 32 || c > 126) {
        return;
    }

    if (command_length >= sizeof(command_buffer) - 1) {
        return;
    }

    command_buffer[command_length++] = c;
    terminal_putchar(c);
}

static void vsh_handle_scancode(uint8_t scancode) {
    static const char scancode_map[128] = {
        [0x01] = 27,
        [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4', [0x06] = '5',
        [0x07] = '6', [0x08] = '7', [0x09] = '8', [0x0A] = '9', [0x0B] = '0',
        [0x0C] = '-', [0x0D] = '=', [0x0E] = '\b', [0x0F] = '\t',
        [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r', [0x14] = 't',
        [0x15] = 'y', [0x16] = 'u', [0x17] = 'i', [0x18] = 'o', [0x19] = 'p',
        [0x1A] = '[', [0x1B] = ']', [0x1C] = '\n',
        [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f', [0x22] = 'g',
        [0x23] = 'h', [0x24] = 'j', [0x25] = 'k', [0x26] = 'l',
        [0x27] = ';', [0x28] = '\'', [0x29] = '`', [0x2B] = '\\',
        [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c', [0x2F] = 'v', [0x30] = 'b',
        [0x31] = 'n', [0x32] = 'm', [0x33] = ',', [0x34] = '.', [0x35] = '/',
        [0x39] = ' '
    };

    static const char scancode_map_shift[128] = {
        [0x01] = 27,
        [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$', [0x06] = '%',
        [0x07] = '^', [0x08] = '&', [0x09] = '*', [0x0A] = '(', [0x0B] = ')',
        [0x0C] = '_', [0x0D] = '+', [0x0E] = '\b', [0x0F] = '\t',
        [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R', [0x14] = 'T',
        [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I', [0x18] = 'O', [0x19] = 'P',
        [0x1A] = '{', [0x1B] = '}', [0x1C] = '\n',
        [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F', [0x22] = 'G',
        [0x23] = 'H', [0x24] = 'J', [0x25] = 'K', [0x26] = 'L',
        [0x27] = ':', [0x28] = '"', [0x29] = '~', [0x2B] = '|',
        [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C', [0x2F] = 'V', [0x30] = 'B',
        [0x31] = 'N', [0x32] = 'M', [0x33] = '<', [0x34] = '>', [0x35] = '?',
        [0x39] = ' '
    };

    if (gui_demo_active || network_gui_active) {
        if (scancode == 0x01u) {
            if (network_gui_active) {
                vsh_network_gui_close();
            } else {
                if (mouse_render_enabled) {
                    vsh_mouse_cursor_plot(mouse_cursor_x, mouse_cursor_y, 0u);
                }
                gui_stop();
                gui_demo_active = 0u;
                mouse_render_enabled = 0u;
                terminal_clear_screen();
                terminal_write("GUI demo closed.\n");
                vsh_prompt();
            }
        }
        return;
    }

    if (scancode == 0xE0) {
        keyboard_extended_prefix = 1;
        return;
    }

    if (keyboard_extended_prefix) {
        keyboard_extended_prefix = 0;
        return;
    }

    if (scancode == 0x2A || scancode == 0x36) {
        keyboard_shift_held = 1;
        return;
    }

    if (scancode == 0xAA || scancode == 0xB6) {
        keyboard_shift_held = 0;
        return;
    }

    if (scancode >= 128u) {
        return;
    }

    if ((scancode & 0x80u) != 0) {
        return;
    }

    char c = keyboard_shift_held ? scancode_map_shift[scancode] : scancode_map[scancode];
    if (c == 0) {
        return;
    }

    vsh_handle_char(c);
}

static void vsh_serial_input_task(void) {
    for (size_t i = 0; i < 32u; i++) {
        char serial_char;
        if (!serial_poll_char(&serial_char)) {
            break;
        }
        if (serial_char == '\r') {
            vsh_handle_char('\n');
        } else if (serial_char == 0x7Fu) {
            vsh_handle_char('\b');
        } else {
            vsh_handle_char(serial_char);
        }
    }
}

static void vsh_keyboard_input_task(void) {
    for (size_t i = 0; i < 32u; i++) {
        uint8_t scancode = keyboard_poll_scancode();
        if (scancode == 0u) {
            break;
        }
        vsh_handle_scancode(scancode);
    }

    if (!keyboard_overflow_reported && keyboard_queue_overflowed()) {
        terminal_write("Warning: PS/2 keyboard input queue overflowed; input was dropped.\n");
        keyboard_overflow_reported = 1u;
    }
}

static void vsh_mouse_task(void) {
    vsh_mouse_render_tick();
    vsh_network_gui_refresh();
}

void vsh_start(uint32_t magic, const struct multiboot_info* mbi) {
    (void)magic;
    (void)mbi;

    vsh_restart_state();
    terminal_write("vSH ready. Type help for commands.\n");
    vsh_prompt();
    if (scheduler_register_task("vSH serial input", vsh_serial_input_task) != 0 ||
        scheduler_register_task("vSH keyboard input", vsh_keyboard_input_task) != 0 ||
        scheduler_register_task("vSH mouse", vsh_mouse_task) != 0) {
        terminal_write("Unable to register vSH scheduler task.\n");
        return;
    }
    scheduler_start();
}
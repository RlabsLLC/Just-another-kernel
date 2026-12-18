#include "gui.h"

#include <stddef.h>

#include "Drivers/DriverState.h"
#include "kernel/kernel_utils.h"

static const uint32_t GUI_DESKTOP_COLOR = 0x18324Au;
static const uint32_t GUI_WINDOW_BORDER_COLOR = 0xB7C7D8u;
static const uint32_t GUI_WINDOW_COLOR = 0xEAF0F6u;
static const uint32_t GUI_TITLE_COLOR = 0x254A68u;
static const uint32_t GUI_TEXT_COLOR = 0x14212Bu;
static const uint32_t GUI_BUTTON_COLOR = 0xCFDCE8u;
static const uint32_t GUI_BUTTON_CLICKED_COLOR = 0xA9C6A0u;

enum {
    GUI_DEMO_WINDOW_WIDTH = 220u,
    GUI_DEMO_WINDOW_HEIGHT = 140u,
    GUI_DEMO_BUTTON_X = 12u,
    GUI_DEMO_BUTTON_Y = 76u,
    GUI_DEMO_BUTTON_WIDTH = 104u,
    GUI_DEMO_BUTTON_HEIGHT = 28u
};

static uint32_t gui_demo_x;
static uint32_t gui_demo_y;
static uint8_t gui_demo_active;
static uint8_t gui_demo_button_clicked;
static uint8_t gui_left_button_down;
static uint8_t gui_dragging;
static int32_t gui_drag_offset_x;
static int32_t gui_drag_offset_y;

static int gui_draw_demo_window(void) {
    if (gui_draw_window(gui_demo_x, gui_demo_y, GUI_DEMO_WINDOW_WIDTH, GUI_DEMO_WINDOW_HEIGHT,
                        "iX Desktop") != 0 ||
        gui_draw_label(gui_demo_x + 12u, gui_demo_y + 36u, "Drag title; click button") != 0 ||
        gui_draw_label(gui_demo_x + 12u, gui_demo_y + 112u, "Press Esc to close") != 0) {
        return -1;
    }

    if (gui_demo_button_clicked) {
        if (terminal_fill_rect(gui_demo_x + GUI_DEMO_BUTTON_X, gui_demo_y + GUI_DEMO_BUTTON_Y,
                               GUI_DEMO_BUTTON_WIDTH, GUI_DEMO_BUTTON_HEIGHT,
                               GUI_BUTTON_CLICKED_COLOR) != 0 ||
            terminal_draw_text_at(gui_demo_x + GUI_DEMO_BUTTON_X + 20u,
                                  gui_demo_y + GUI_DEMO_BUTTON_Y + 6u, "Clicked!",
                                  GUI_TEXT_COLOR, GUI_BUTTON_CLICKED_COLOR) != 0) {
            return -1;
        }
        return 0;
    }

    return gui_draw_button(gui_demo_x + GUI_DEMO_BUTTON_X, gui_demo_y + GUI_DEMO_BUTTON_Y,
                           GUI_DEMO_BUTTON_WIDTH, GUI_DEMO_BUTTON_HEIGHT, "Demo button");
}

static int gui_text_length(const char* text, size_t* length_out) {
    if (text == 0 || length_out == 0) {
        return -1;
    }
    size_t length = 0;
    while (text[length] != '\0') {
        if (length >= 64u) {
            return -1;
        }
        length++;
    }
    *length_out = length;
    return 0;
}

int gui_draw_window(uint32_t x, uint32_t y, uint32_t width, uint32_t height, const char* title) {
    size_t title_length = 0;
    if (!framebuffer_video_enabled || gui_text_length(title, &title_length) != 0 ||
        width < 24u || height < 28u || title_length > (width - 16u) / 8u ||
        width - 1u > (uint32_t)-1 - x || height - 1u > (uint32_t)-1 - y) {
        return -1;
    }
    if (terminal_fill_rect(x, y, width, height, GUI_WINDOW_BORDER_COLOR) != 0 ||
        terminal_fill_rect(x + 2u, y + 20u, width - 4u, height - 22u, GUI_WINDOW_COLOR) != 0 ||
        terminal_fill_rect(x + 2u, y + 2u, width - 4u, 16u, GUI_TITLE_COLOR) != 0 ||
        terminal_draw_text_at(x + 8u, y + 2u, title, 0xFFFFFFFFu, GUI_TITLE_COLOR) != 0) {
        return -1;
    }
    return 0;
}

int gui_draw_button(uint32_t x, uint32_t y, uint32_t width, uint32_t height, const char* label) {
    size_t length = 0;
    if (!framebuffer_video_enabled || gui_text_length(label, &length) != 0 ||
        width < 12u || height < 20u || length > (width - 4u) / 8u ||
        width - 1u > (uint32_t)-1 - x ||
        height - 1u > (uint32_t)-1 - y) {
        return -1;
    }
    if (terminal_fill_rect(x, y, width, height, GUI_WINDOW_BORDER_COLOR) != 0 ||
        terminal_fill_rect(x + 2u, y + 2u, width - 4u, height - 4u, GUI_BUTTON_COLOR) != 0) {
        return -1;
    }
    uint32_t text_width = (uint32_t)length * 8u;
    uint32_t text_x = x + (width > text_width ? (width - text_width) / 2u : 2u);
    uint32_t text_y = y + (height - 16u) / 2u;
    return terminal_draw_text_at(text_x, text_y, label, GUI_TEXT_COLOR, GUI_BUTTON_COLOR);
}

int gui_draw_label(uint32_t x, uint32_t y, const char* text) {
    if (!framebuffer_video_enabled || text == 0) {
        return -1;
    }
    return terminal_draw_text_at(x, y, text, GUI_TEXT_COLOR, GUI_WINDOW_COLOR);
}

int gui_draw_demo(void) {
    if (!framebuffer_video_enabled || framebuffer_width < GUI_DEMO_WINDOW_WIDTH + 20u ||
        framebuffer_height < GUI_DEMO_WINDOW_HEIGHT + 20u) {
        return -1;
    }

    gui_demo_x = (framebuffer_width - GUI_DEMO_WINDOW_WIDTH) / 2u;
    gui_demo_y = (framebuffer_height - GUI_DEMO_WINDOW_HEIGHT) / 2u;
    gui_demo_button_clicked = 0u;
    gui_left_button_down = 0u;
    gui_dragging = 0u;
    gui_demo_active = 0u;
    if (terminal_fill_rect(0u, 0u, framebuffer_width, framebuffer_height, GUI_DESKTOP_COLOR) != 0 ||
        gui_draw_demo_window() != 0) {
        return -1;
    }
    gui_demo_active = 1u;
    return 0;
}

int gui_process_mouse(int32_t pointer_x, int32_t pointer_y, uint8_t buttons) {
    if (!gui_demo_active) {
        return -1;
    }

    uint8_t left_down = (buttons & 0x01u) != 0u;
    uint8_t left_pressed = left_down && !gui_left_button_down;
    if (left_pressed) {
        int32_t local_x = pointer_x - (int32_t)gui_demo_x;
        int32_t local_y = pointer_y - (int32_t)gui_demo_y;
        if (local_x >= 2 && local_x < (int32_t)GUI_DEMO_WINDOW_WIDTH - 2 &&
            local_y >= 2 && local_y < 18) {
            gui_dragging = 1u;
            gui_drag_offset_x = local_x;
            gui_drag_offset_y = local_y;
        } else if (local_x >= (int32_t)GUI_DEMO_BUTTON_X &&
                   local_x < (int32_t)(GUI_DEMO_BUTTON_X + GUI_DEMO_BUTTON_WIDTH) &&
                   local_y >= (int32_t)GUI_DEMO_BUTTON_Y &&
                   local_y < (int32_t)(GUI_DEMO_BUTTON_Y + GUI_DEMO_BUTTON_HEIGHT)) {
            gui_demo_button_clicked = 1u;
            if (gui_draw_demo_window() != 0) {
                return -1;
            }
        }
    }

    if (gui_dragging && left_down) {
        int32_t max_x = (int32_t)(framebuffer_width - GUI_DEMO_WINDOW_WIDTH);
        int32_t max_y = (int32_t)(framebuffer_height - GUI_DEMO_WINDOW_HEIGHT);
        int32_t next_x = pointer_x - gui_drag_offset_x;
        int32_t next_y = pointer_y - gui_drag_offset_y;
        if (next_x < 0) {
            next_x = 0;
        } else if (next_x > max_x) {
            next_x = max_x;
        }
        if (next_y < 0) {
            next_y = 0;
        } else if (next_y > max_y) {
            next_y = max_y;
        }

        if ((uint32_t)next_x != gui_demo_x || (uint32_t)next_y != gui_demo_y) {
            uint32_t old_x = gui_demo_x;
            uint32_t old_y = gui_demo_y;
            gui_demo_x = (uint32_t)next_x;
            gui_demo_y = (uint32_t)next_y;
            if (terminal_fill_rect(old_x, old_y, GUI_DEMO_WINDOW_WIDTH, GUI_DEMO_WINDOW_HEIGHT,
                                   GUI_DESKTOP_COLOR) != 0 ||
                gui_draw_demo_window() != 0) {
                return -1;
            }
        }
    }

    if (!left_down) {
        gui_dragging = 0u;
    }
    gui_left_button_down = left_down;
    return 0;
}

void gui_stop(void) {
    gui_demo_active = 0u;
    gui_dragging = 0u;
    gui_left_button_down = 0u;
}

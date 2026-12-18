#ifndef TERMINAL_DRIVER_H
#define TERMINAL_DRIVER_H

#include <stdint.h>

void serial_try_initialize(void);
uint8_t serial_poll_char(char* out_char);
void video_try_initialize(uint32_t boot_magic, uint32_t boot_info_addr);
void detect_drivers(void);
void pci_detect_devices(void);
uint32_t pci_config_read32(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset);
void pci_config_write32(uint8_t bus, uint8_t device, uint8_t function, uint8_t offset,
                        uint32_t value);
uint8_t keyboard_poll_scancode(void);
uint8_t keyboard_irq_enable(void);
void keyboard_irq_handler(void);
uint8_t keyboard_queue_overflowed(void);
void mouse_try_initialize(void);
uint8_t mouse_is_available(void);
uint8_t mouse_poll_packet(int8_t* dx, int8_t* dy, uint8_t* buttons);
void platform_request_reboot(void);
void terminal_boot_delay_ticks(uint32_t ticks);
uint8_t disk_try_initialize(void);
uint32_t disk_sector_count(void);
uint8_t disk_read_sectors(uint32_t lba, uint8_t count, void* buffer);
uint8_t disk_write_sectors(uint32_t lba, uint8_t count, const void* buffer);

#endif
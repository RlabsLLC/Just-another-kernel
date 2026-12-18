#include <stddef.h>
#include <stdint.h>

#include "../DriverState.h"
#include "../Legacy/TerminalDriver.h"
#include "DriverFramework.h"
#include "Network.h"
#include "../../kernel/kernel_utils.h"
#include "../../kernel/scheduler.h"

enum {
    RTL8139_VENDOR_ID = 0x10ECu,
    RTL8139_DEVICE_ID = 0x8139u,
    RTL8139_RX_RING_SIZE = 8192u,
    RTL8139_RX_BUFFER_SIZE = RTL8139_RX_RING_SIZE + 16u,
    RTL8139_TX_BUFFER_SIZE = 1536u,
    RTL8139_TX_BUFFER_COUNT = 4u,
    NETWORK_FRAME_CAPACITY = 1600u,
    NETWORK_DHCP_XID = 0x69584E54u,
    NETWORK_DHCP_RETRY_TICKS = 5000u,
    NETWORK_DHCP_MAX_RETRIES = 4u,
    RTL8139_REG_MAC = 0x00u,
    RTL8139_REG_TX_STATUS = 0x10u,
    RTL8139_REG_TX_ADDRESS = 0x20u,
    RTL8139_REG_RX_BUFFER = 0x30u,
    RTL8139_REG_COMMAND = 0x37u,
    RTL8139_REG_CAPR = 0x38u,
    RTL8139_REG_IMR = 0x3Cu,
    RTL8139_REG_ISR = 0x3Eu,
    RTL8139_REG_TX_CONFIG = 0x40u,
    RTL8139_REG_RX_CONFIG = 0x44u,
    RTL8139_REG_CONFIG1 = 0x52u,
    RTL8139_COMMAND_RX_EMPTY = 0x01u,
    RTL8139_COMMAND_RESET = 0x10u,
    RTL8139_RX_STATUS_OK = 0x0001u,
    RTL8139_TX_STATUS_OK = 0x00008000u,
    RTL8139_TX_STATUS_ABORTED = 0x00004000u
};

enum network_state {
    NETWORK_STATE_NO_ADAPTER,
    NETWORK_STATE_DISCONNECTED,
    NETWORK_STATE_DHCP_DISCOVERING,
    NETWORK_STATE_DHCP_REQUESTING,
    NETWORK_STATE_CONNECTED,
    NETWORK_STATE_FAILED
};

static uint16_t rtl8139_io_base;
static uint8_t rtl8139_ready;
static uint8_t rtl8139_mac[6];
static uint8_t rtl8139_rx_ring[RTL8139_RX_BUFFER_SIZE] __attribute__((aligned(256)));
static uint8_t rtl8139_tx_buffers[RTL8139_TX_BUFFER_COUNT][RTL8139_TX_BUFFER_SIZE]
    __attribute__((aligned(4)));
static uint8_t rtl8139_tx_busy[RTL8139_TX_BUFFER_COUNT];
static uint8_t rtl8139_tx_index;
static uint16_t rtl8139_rx_offset;
static uint8_t network_state;
static uint32_t network_ipv4;
static uint32_t network_subnet;
static uint32_t network_gateway;
static uint32_t network_dns;
static uint32_t network_offered_ipv4;
static uint32_t network_dhcp_server;
static uint32_t network_last_dhcp_tick;
static uint8_t network_dhcp_retries;
static uint16_t network_ip_identifier;

static uint8_t network_in8(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "dN"(port));
    return value;
}

static uint32_t network_in32(uint16_t port) {
    uint32_t value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "dN"(port));
    return value;
}

static void network_out8(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "dN"(port) : "memory");
}

static void network_out16(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0, %1" : : "a"(value), "dN"(port) : "memory");
}

static void network_out32(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %0, %1" : : "a"(value), "dN"(port) : "memory");
}

static uint16_t network_read_be16(const uint8_t* bytes) {
    return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

static uint32_t network_read_be32(const uint8_t* bytes) {
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | bytes[3];
}

static void network_write_be16(uint8_t* bytes, uint16_t value) {
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

static void network_write_be32(uint8_t* bytes, uint32_t value) {
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

static uint32_t network_ipv4_from_bytes(const uint8_t* bytes) {
    return network_read_be32(bytes);
}

static void network_print_ipv4(uint32_t address) {
    terminal_write_uint((address >> 24) & 0xFFu);
    terminal_putchar('.');
    terminal_write_uint((address >> 16) & 0xFFu);
    terminal_putchar('.');
    terminal_write_uint((address >> 8) & 0xFFu);
    terminal_putchar('.');
    terminal_write_uint(address & 0xFFu);
}

static int rtl8139_initialize(void) {
    rtl8139_ready = 0u;
    rtl8139_io_base = 0u;

    for (size_t i = 0; i < pci_device_count; i++) {
        const struct pci_device_info* device = &pci_devices[i];
        if (device->vendor_id != RTL8139_VENDOR_ID ||
            device->device_id != RTL8139_DEVICE_ID) {
            continue;
        }

        uint32_t bar0 = pci_config_read32(device->bus, device->device,
                                          device->function, 0x10u);
        if ((bar0 & 0x01u) == 0u) {
            return 0;
        }
        uint32_t io_base = bar0 & 0xFFFFFFFCu;
        if (io_base == 0u || io_base + RTL8139_REG_CONFIG1 >= 0x10000u) {
            return 0;
        }

        uint32_t command = pci_config_read32(device->bus, device->device,
                                             device->function, 0x04u);
        pci_config_write32(device->bus, device->device, device->function, 0x04u,
                           (command & 0xFFFFu) | 0x0005u);
        rtl8139_io_base = (uint16_t)io_base;
        network_out8((uint16_t)(rtl8139_io_base + RTL8139_REG_CONFIG1), 0x00u);
        network_out8((uint16_t)(rtl8139_io_base + RTL8139_REG_COMMAND),
                     RTL8139_COMMAND_RESET);

        uint8_t reset_complete = 0u;
        for (uint32_t spin = 0; spin < 1000000u; spin++) {
            if ((network_in8((uint16_t)(rtl8139_io_base + RTL8139_REG_COMMAND)) &
                 RTL8139_COMMAND_RESET) == 0u) {
                reset_complete = 1u;
                break;
            }
        }
        if (!reset_complete) {
            rtl8139_io_base = 0u;
            return 0;
        }

        uint8_t mac_all_zero = 1u;
        uint8_t mac_all_ff = 1u;
        for (size_t octet = 0; octet < sizeof(rtl8139_mac); octet++) {
            rtl8139_mac[octet] = network_in8((uint16_t)(rtl8139_io_base +
                                                        RTL8139_REG_MAC + octet));
            if (rtl8139_mac[octet] != 0u) {
                mac_all_zero = 0u;
            }
            if (rtl8139_mac[octet] != 0xFFu) {
                mac_all_ff = 0u;
            }
        }
        if (mac_all_zero || mac_all_ff) {
            rtl8139_io_base = 0u;
            return 0;
        }

        for (size_t byte = 0; byte < sizeof(rtl8139_rx_ring); byte++) {
            rtl8139_rx_ring[byte] = 0u;
        }
        for (size_t slot = 0; slot < RTL8139_TX_BUFFER_COUNT; slot++) {
            rtl8139_tx_busy[slot] = 0u;
        }
        rtl8139_tx_index = 0u;
        rtl8139_rx_offset = 0u;
        network_out32((uint16_t)(rtl8139_io_base + RTL8139_REG_RX_BUFFER),
                      (uint32_t)(uintptr_t)rtl8139_rx_ring);
        network_out16((uint16_t)(rtl8139_io_base + RTL8139_REG_CAPR), 0xFFF0u);
        network_out16((uint16_t)(rtl8139_io_base + RTL8139_REG_IMR), 0u);
        network_out16((uint16_t)(rtl8139_io_base + RTL8139_REG_ISR), 0xFFFFu);
        network_out32((uint16_t)(rtl8139_io_base + RTL8139_REG_RX_CONFIG), 0x0000008Fu);
        network_out8((uint16_t)(rtl8139_io_base + RTL8139_REG_COMMAND), 0x0Cu);
        rtl8139_ready = 1u;
        network_state = NETWORK_STATE_DISCONNECTED;
        return 1;
    }

    network_state = NETWORK_STATE_NO_ADAPTER;
    return 0;
}

static uint8_t rtl8139_transmit(const uint8_t* frame, size_t frame_length) {
    if (!rtl8139_ready || frame == 0 || frame_length < 14u ||
        frame_length > RTL8139_TX_BUFFER_SIZE) {
        return 0u;
    }

    uint8_t slot = rtl8139_tx_index;
    if (rtl8139_tx_busy[slot]) {
        uint32_t status = network_in32((uint16_t)(rtl8139_io_base +
            RTL8139_REG_TX_STATUS + (uint16_t)slot * 4u));
        if ((status & (RTL8139_TX_STATUS_OK | RTL8139_TX_STATUS_ABORTED)) == 0u) {
            return 0u;
        }
        rtl8139_tx_busy[slot] = 0u;
    }

    size_t wire_length = frame_length < 60u ? 60u : frame_length;
    for (size_t i = 0; i < wire_length; i++) {
        rtl8139_tx_buffers[slot][i] = i < frame_length ? frame[i] : 0u;
    }
    __asm__ volatile ("" : : : "memory");
    network_out32((uint16_t)(rtl8139_io_base + RTL8139_REG_TX_ADDRESS +
                             (uint16_t)slot * 4u),
                  (uint32_t)(uintptr_t)rtl8139_tx_buffers[slot]);
    network_out32((uint16_t)(rtl8139_io_base + RTL8139_REG_TX_STATUS +
                             (uint16_t)slot * 4u), (uint32_t)wire_length);
    rtl8139_tx_busy[slot] = 1u;
    rtl8139_tx_index = (uint8_t)((slot + 1u) % RTL8139_TX_BUFFER_COUNT);
    return 1u;
}

static uint8_t rtl8139_rx_byte(uint16_t offset) {
    return rtl8139_rx_ring[offset & (RTL8139_RX_RING_SIZE - 1u)];
}

static void rtl8139_rx_copy(uint16_t offset, uint8_t* output, size_t length) {
    for (size_t i = 0; i < length; i++) {
        output[i] = rtl8139_rx_byte((uint16_t)(offset + i));
    }
}

static uint8_t rtl8139_receive(uint8_t* frame, size_t capacity, size_t* length_out) {
    if (!rtl8139_ready || frame == 0 || length_out == 0 ||
        (network_in8((uint16_t)(rtl8139_io_base + RTL8139_REG_COMMAND)) &
         RTL8139_COMMAND_RX_EMPTY) != 0u) {
        return 0u;
    }

    uint16_t status = (uint16_t)rtl8139_rx_byte(rtl8139_rx_offset) |
                      ((uint16_t)rtl8139_rx_byte((uint16_t)(rtl8139_rx_offset + 1u)) << 8);
    uint16_t packet_length =
        (uint16_t)rtl8139_rx_byte((uint16_t)(rtl8139_rx_offset + 2u)) |
        ((uint16_t)rtl8139_rx_byte((uint16_t)(rtl8139_rx_offset + 3u)) << 8);

    if ((status & RTL8139_RX_STATUS_OK) == 0u || packet_length < 18u ||
        packet_length > NETWORK_FRAME_CAPACITY + 4u) {
        network_out8((uint16_t)(rtl8139_io_base + RTL8139_REG_COMMAND), 0x0Cu);
        rtl8139_rx_offset = 0u;
        network_out16((uint16_t)(rtl8139_io_base + RTL8139_REG_CAPR), 0xFFF0u);
        return 0u;
    }

    size_t frame_length = (size_t)packet_length - 4u;
    if (frame_length > capacity) {
        return 0u;
    }

    rtl8139_rx_copy((uint16_t)(rtl8139_rx_offset + 4u), frame, frame_length);
    *length_out = frame_length;
    rtl8139_rx_offset = (uint16_t)((rtl8139_rx_offset + packet_length + 7u) & 0xFFF8u);
    rtl8139_rx_offset &= (RTL8139_RX_RING_SIZE - 1u);
    network_out16((uint16_t)(rtl8139_io_base + RTL8139_REG_CAPR),
                  (uint16_t)(rtl8139_rx_offset - 16u));
    return 1u;
}

static uint16_t network_ipv4_checksum(const uint8_t* bytes, size_t length) {
    uint32_t sum = 0u;
    for (size_t i = 0; i < length; i += 2u) {
        sum += ((uint32_t)bytes[i] << 8) | bytes[i + 1u];
    }
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

static size_t network_build_dhcp_packet(uint8_t* frame, uint8_t message_type,
                                        uint32_t requested_ip, uint32_t server_ip) {
    const size_t ethernet_length = 14u;
    const size_t ip_length = 20u;
    const size_t udp_length = 8u;
    const size_t bootp_length = 240u;
    const size_t dhcp_length = 300u;
    size_t frame_length = ethernet_length + ip_length + udp_length + dhcp_length;

    for (size_t i = 0; i < frame_length; i++) {
        frame[i] = 0u;
    }
    for (size_t i = 0; i < 6u; i++) {
        frame[i] = 0xFFu;
        frame[6u + i] = rtl8139_mac[i];
    }
    network_write_be16(frame + 12u, 0x0800u);

    uint8_t* ip = frame + ethernet_length;
    ip[0] = 0x45u;
    network_write_be16(ip + 2u, (uint16_t)(ip_length + udp_length + dhcp_length));
    network_write_be16(ip + 4u, ++network_ip_identifier);
    network_write_be16(ip + 6u, 0x4000u);
    ip[8] = 64u;
    ip[9] = 17u;
    network_write_be32(ip + 16u, 0xFFFFFFFFu);
    network_write_be16(ip + 10u, network_ipv4_checksum(ip, ip_length));

    uint8_t* udp = ip + ip_length;
    network_write_be16(udp, 68u);
    network_write_be16(udp + 2u, 67u);
    network_write_be16(udp + 4u, (uint16_t)(udp_length + dhcp_length));

    uint8_t* bootp = udp + udp_length;
    bootp[0] = 1u;
    bootp[1] = 1u;
    bootp[2] = 6u;
    network_write_be32(bootp + 4u, NETWORK_DHCP_XID);
    network_write_be16(bootp + 10u, 0x8000u);
    for (size_t i = 0; i < 6u; i++) {
        bootp[28u + i] = rtl8139_mac[i];
    }
    bootp[236u] = 99u;
    bootp[237u] = 130u;
    bootp[238u] = 83u;
    bootp[239u] = 99u;

    size_t option = bootp_length;
    bootp[option++] = 53u;
    bootp[option++] = 1u;
    bootp[option++] = message_type;
    if (message_type == 3u) {
        bootp[option++] = 50u;
        bootp[option++] = 4u;
        network_write_be32(bootp + option, requested_ip);
        option += 4u;
        bootp[option++] = 54u;
        bootp[option++] = 4u;
        network_write_be32(bootp + option, server_ip);
        option += 4u;
    }
    bootp[option++] = 61u;
    bootp[option++] = 7u;
    bootp[option++] = 1u;
    for (size_t i = 0; i < 6u; i++) {
        bootp[option++] = rtl8139_mac[i];
    }
    bootp[option++] = 55u;
    bootp[option++] = 4u;
    bootp[option++] = 1u;
    bootp[option++] = 3u;
    bootp[option++] = 6u;
    bootp[option++] = 51u;
    bootp[option] = 255u;
    return frame_length;
}

static uint8_t network_send_dhcp(uint8_t message_type, uint32_t requested_ip,
                                 uint32_t server_ip) {
    uint8_t frame[NETWORK_FRAME_CAPACITY];
    size_t length = network_build_dhcp_packet(frame, message_type, requested_ip, server_ip);
    return rtl8139_transmit(frame, length);
}

static int network_begin_dhcp(void) {
    network_ipv4 = 0u;
    network_subnet = 0u;
    network_gateway = 0u;
    network_dns = 0u;
    network_offered_ipv4 = 0u;
    network_dhcp_server = 0u;
    network_dhcp_retries = 1u;
    network_last_dhcp_tick = kernel_timer_ticks;
    network_state = NETWORK_STATE_DHCP_DISCOVERING;
    if (!network_send_dhcp(1u, 0u, 0u)) {
        network_state = NETWORK_STATE_FAILED;
        return -1;
    }
    return 0;
}

static void network_send_arp_reply(const uint8_t* request) {
    uint8_t reply[60];
    for (size_t i = 0; i < sizeof(reply); i++) {
        reply[i] = 0u;
    }
    for (size_t i = 0; i < 6u; i++) {
        reply[i] = request[22u + i];
        reply[6u + i] = rtl8139_mac[i];
    }
    network_write_be16(reply + 12u, 0x0806u);
    network_write_be16(reply + 14u, 1u);
    network_write_be16(reply + 16u, 0x0800u);
    reply[18] = 6u;
    reply[19] = 4u;
    network_write_be16(reply + 20u, 2u);
    for (size_t i = 0; i < 6u; i++) {
        reply[22u + i] = rtl8139_mac[i];
    }
    network_write_be32(reply + 28u, network_ipv4);
    for (size_t i = 0; i < 6u; i++) {
        reply[32u + i] = request[22u + i];
    }
    network_write_be32(reply + 38u, network_ipv4_from_bytes(request + 28u));
    (void)rtl8139_transmit(reply, sizeof(reply));
}

static void network_parse_arp(const uint8_t* frame, size_t length) {
    if (length < 42u || network_read_be16(frame + 14u) != 1u ||
        network_read_be16(frame + 16u) != 0x0800u ||
        frame[18] != 6u || frame[19] != 4u ||
        network_read_be16(frame + 20u) != 1u ||
        network_state != NETWORK_STATE_CONNECTED ||
        network_ipv4_from_bytes(frame + 38u) != network_ipv4) {
        return;
    }
    network_send_arp_reply(frame);
}

static uint8_t network_dhcp_options(const uint8_t* bootp, size_t length,
                                    uint8_t* message_type_out,
                                    uint32_t* server_out,
                                    uint32_t* subnet_out,
                                    uint32_t* gateway_out,
                                    uint32_t* dns_out) {
    if (length < 240u || bootp[236u] != 99u || bootp[237u] != 130u ||
        bootp[238u] != 83u || bootp[239u] != 99u) {
        return 0u;
    }
    size_t offset = 240u;
    while (offset < length) {
        uint8_t code = bootp[offset++];
        if (code == 0u) {
            continue;
        }
        if (code == 255u) {
            break;
        }
        if (offset >= length) {
            return 0u;
        }
        uint8_t option_length = bootp[offset++];
        if (option_length > length - offset) {
            return 0u;
        }
        const uint8_t* value = bootp + offset;
        if (code == 53u && option_length == 1u) {
            *message_type_out = value[0];
        } else if (code == 54u && option_length == 4u) {
            *server_out = network_read_be32(value);
        } else if (code == 1u && option_length == 4u) {
            *subnet_out = network_read_be32(value);
        } else if (code == 3u && option_length >= 4u) {
            *gateway_out = network_read_be32(value);
        } else if (code == 6u && option_length >= 4u) {
            *dns_out = network_read_be32(value);
        }
        offset += option_length;
    }
    return 1u;
}

static void network_parse_dhcp(const uint8_t* packet, size_t length,
                               uint32_t source_ip) {
    if (length < 20u || (packet[0] >> 4) != 4u || packet[9] != 17u) {
        return;
    }
    size_t ip_header_length = (size_t)(packet[0] & 0x0Fu) * 4u;
    uint16_t ip_total_length = network_read_be16(packet + 2u);
    if (ip_header_length < 20u || ip_total_length > length ||
        ip_total_length < ip_header_length + 8u) {
        return;
    }

    const uint8_t* udp = packet + ip_header_length;
    uint16_t udp_length = network_read_be16(udp + 4u);
    if (network_read_be16(udp) != 67u || network_read_be16(udp + 2u) != 68u ||
        udp_length < 8u + 240u ||
        udp_length > ip_total_length - ip_header_length) {
        return;
    }
    const uint8_t* bootp = udp + 8u;
    size_t bootp_length = udp_length - 8u;
    if (bootp[0] != 2u || network_read_be32(bootp + 4u) != NETWORK_DHCP_XID ||
        bootp[2] != 6u) {
        return;
    }
    for (size_t i = 0; i < 6u; i++) {
        if (bootp[28u + i] != rtl8139_mac[i]) {
            return;
        }
    }

    uint8_t message_type = 0u;
    uint32_t server = source_ip;
    uint32_t subnet = 0u;
    uint32_t gateway = 0u;
    uint32_t dns = 0u;
    if (!network_dhcp_options(bootp, bootp_length, &message_type, &server,
                              &subnet, &gateway, &dns)) {
        return;
    }

    if (message_type == 2u &&
        network_state == NETWORK_STATE_DHCP_DISCOVERING) {
        network_offered_ipv4 = network_read_be32(bootp + 16u);
        network_dhcp_server = server;
        network_state = NETWORK_STATE_DHCP_REQUESTING;
        network_dhcp_retries = 1u;
        network_last_dhcp_tick = kernel_timer_ticks;
        if (!network_send_dhcp(3u, network_offered_ipv4, network_dhcp_server)) {
            network_state = NETWORK_STATE_FAILED;
        }
    } else if (message_type == 5u &&
               (network_state == NETWORK_STATE_DHCP_REQUESTING ||
                network_state == NETWORK_STATE_DHCP_DISCOVERING)) {
        uint32_t assigned = network_read_be32(bootp + 16u);
        network_ipv4 = assigned != 0u ? assigned : network_offered_ipv4;
        if (network_ipv4 == 0u) {
            network_state = NETWORK_STATE_FAILED;
            return;
        }
        network_subnet = subnet;
        network_gateway = gateway;
        network_dns = dns;
        network_dhcp_server = server;
        network_state = NETWORK_STATE_CONNECTED;
    } else if (message_type == 6u) {
        network_state = NETWORK_STATE_DHCP_DISCOVERING;
        network_offered_ipv4 = 0u;
        if (!network_send_dhcp(1u, 0u, 0u)) {
            network_state = NETWORK_STATE_FAILED;
        }
    }
}

static void network_process_frame(const uint8_t* frame, size_t length) {
    if (length < 14u) {
        return;
    }
    uint16_t type = network_read_be16(frame + 12u);
    if (type == 0x0806u) {
        network_parse_arp(frame, length);
    } else if (type == 0x0800u && length >= 34u) {
        const uint8_t* ip = frame + 14u;
        network_parse_dhcp(ip, length - 14u, network_read_be32(ip + 12u));
    }
}

static void network_service_task(void) {
    uint8_t frame[NETWORK_FRAME_CAPACITY];
    size_t length = 0u;
    for (size_t packet = 0; packet < 16u; packet++) {
        if (!rtl8139_receive(frame, sizeof(frame), &length)) {
            break;
        }
        network_process_frame(frame, length);
    }

    if (network_state == NETWORK_STATE_DHCP_DISCOVERING ||
        network_state == NETWORK_STATE_DHCP_REQUESTING) {
        if ((uint32_t)(kernel_timer_ticks - network_last_dhcp_tick) >=
            NETWORK_DHCP_RETRY_TICKS) {
            if (network_dhcp_retries >= NETWORK_DHCP_MAX_RETRIES) {
                network_state = NETWORK_STATE_FAILED;
                return;
            }
            network_dhcp_retries++;
            network_last_dhcp_tick = kernel_timer_ticks;
            uint8_t message_type =
                network_state == NETWORK_STATE_DHCP_REQUESTING ? 3u : 1u;
            uint32_t requested = message_type == 3u ? network_offered_ipv4 : 0u;
            uint32_t server = message_type == 3u ? network_dhcp_server : 0u;
            if (!network_send_dhcp(message_type, requested, server)) {
                network_state = NETWORK_STATE_FAILED;
            }
        }
    }
}

static uint8_t network_driver_initialize(void) {
    return (uint8_t)rtl8139_initialize();
}

int network_register_driver(void) {
    static const struct driver_descriptor rtl8139_driver = {
        "RTL8139 Ethernet", 0xFFFFu, network_driver_initialize
    };
    return driver_register(&rtl8139_driver);
}

int network_init(void) {
    if (!rtl8139_ready) {
        network_state = NETWORK_STATE_NO_ADAPTER;
        return 0;
    }
    if (scheduler_register_task("Ethernet RX/DHCP", network_service_task) != 0) {
        return -1;
    }
    return network_begin_dhcp();
}

int network_connect(const char* network_name, const char* password) {
    if (!rtl8139_ready) {
        return NETWORK_CONNECT_NO_ADAPTER;
    }
    if (network_name == 0 || !kernel_streq(network_name, "Ethernet")) {
        return NETWORK_CONNECT_UNKNOWN_NAME;
    }
    if (password != 0 && password[0] != '\0') {
        return NETWORK_CONNECT_PASSWORD_UNSUPPORTED;
    }
    return network_begin_dhcp() == 0 ? NETWORK_CONNECT_OK :
        NETWORK_CONNECT_TRANSMIT_FAILED;
}

uint8_t network_has_ethernet(void) {
    return rtl8139_ready;
}

uint32_t network_ipv4_address(void) {
    return network_ipv4;
}

const char* network_connection_state_name(void) {
    switch (network_state) {
        case NETWORK_STATE_DISCONNECTED: return "Disconnected";
        case NETWORK_STATE_DHCP_DISCOVERING: return "Requesting DHCP lease";
        case NETWORK_STATE_DHCP_REQUESTING: return "Selecting DHCP offer";
        case NETWORK_STATE_CONNECTED: return "Connected";
        case NETWORK_STATE_FAILED: return "Connection failed";
        default: return "No Ethernet adapter";
    }
}

void network_print_list(void) {
    if (!rtl8139_ready) {
        terminal_write("No supported Ethernet adapter; Wi-Fi scanning is unavailable.\n");
        return;
    }
    terminal_write("Available interface: Ethernet (RTL8139)\n");
    terminal_write("State: ");
    terminal_write(network_connection_state_name());
    terminal_putchar('\n');
    if (network_state == NETWORK_STATE_CONNECTED) {
        terminal_write("IPv4 address: ");
        network_print_ipv4(network_ipv4);
        terminal_putchar('\n');
        if (network_gateway != 0u) {
            terminal_write("Gateway: ");
            network_print_ipv4(network_gateway);
            terminal_putchar('\n');
        }
        if (network_dns != 0u) {
            terminal_write("DNS: ");
            network_print_ipv4(network_dns);
            terminal_putchar('\n');
        }
    }
}

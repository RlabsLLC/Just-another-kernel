#ifndef NETWORK_H
#define NETWORK_H

#include <stdint.h>

enum network_connect_result {
    NETWORK_CONNECT_OK = 0,
    NETWORK_CONNECT_NO_ADAPTER = -1,
    NETWORK_CONNECT_UNKNOWN_NAME = -2,
    NETWORK_CONNECT_PASSWORD_UNSUPPORTED = -3,
    NETWORK_CONNECT_TRANSMIT_FAILED = -4
};

int network_register_driver(void);
int network_init(void);
int network_connect(const char* network_name, const char* password);
void network_print_list(void);
uint8_t network_has_ethernet(void);
const char* network_connection_state_name(void);
uint32_t network_ipv4_address(void);

#endif

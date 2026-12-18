#ifndef DRIVER_FRAMEWORK_H
#define DRIVER_FRAMEWORK_H

#include <stdint.h>

typedef uint8_t (*driver_initialize_fn)(void);

struct driver_descriptor {
    const char* name;
    uint16_t io_base;
    driver_initialize_fn initialize;
};

int driver_register(const struct driver_descriptor* driver);
void driver_initialize_all(void);

#endif

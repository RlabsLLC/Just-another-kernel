#include <stddef.h>

#include "../DriverState.h"
#include "DriverFramework.h"

enum { DRIVER_REGISTRY_CAPACITY = 16 };
enum { DRIVER_NAME_CAPACITY = 64 };

struct registered_driver {
    char name[DRIVER_NAME_CAPACITY];
    uint16_t io_base;
    driver_initialize_fn initialize;
    uint8_t initialized;
};

static struct registered_driver registry[DRIVER_REGISTRY_CAPACITY];
static size_t registry_count;

static void driver_record_status(const struct registered_driver* driver, uint8_t ready) {
    if (driver_status_count >= DRIVER_STATUS_CAPACITY) {
        driver_status_overflowed = 1u;
        return;
    }
    driver_statuses[driver_status_count++] =
        (struct driver_status){ driver->name, driver->io_base, ready };
}

int driver_register(const struct driver_descriptor* driver) {
    if (driver == 0 || driver->name == 0 || driver->name[0] == '\0' ||
        driver->initialize == 0 || registry_count >= DRIVER_REGISTRY_CAPACITY) {
        return -1;
    }

    size_t name_length = 0;
    while (driver->name[name_length] != '\0') {
        if (name_length + 1u >= DRIVER_NAME_CAPACITY) {
            return -1;
        }
        name_length++;
    }

    for (size_t i = 0; i < registry_count; i++) {
        size_t j = 0;
        while (registry[i].name[j] != '\0' && driver->name[j] != '\0' &&
               registry[i].name[j] == driver->name[j]) {
            j++;
        }
        if (registry[i].name[j] == '\0' && driver->name[j] == '\0') {
            return -1;
        }
    }

    struct registered_driver* registered = &registry[registry_count++];
    for (size_t i = 0; i <= name_length; i++) {
        registered->name[i] = driver->name[i];
    }
    registered->io_base = driver->io_base;
    registered->initialize = driver->initialize;
    registered->initialized = 0u;
    if (driver_status_count != 0u) {
        driver_initialize_all();
    }
    return 0;
}

void driver_initialize_all(void) {
    for (size_t i = 0; i < registry_count; i++) {
        if (registry[i].initialized) {
            continue;
        }
        uint8_t ready = registry[i].initialize();
        driver_record_status(&registry[i], ready);
        registry[i].initialized = 1u;
    }
}

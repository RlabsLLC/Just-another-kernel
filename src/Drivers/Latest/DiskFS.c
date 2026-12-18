#include <stddef.h>
#include <stdint.h>

#include "../../kernel/kernel_utils.h"
#include "../DriverState.h"
#include "DiskFS.h"
#include "TerminalDriver.h"
#include "VirtualFS.h"

enum {
    DISKFS_MBR_PARTITION_TYPE = 0xDAu,
    DISKFS_MIN_PARTITION_LBA = 34u,
    DISKFS_SLOT_SECTORS = 160u,
    DISKFS_REQUIRED_SECTORS = DISKFS_SLOT_SECTORS * 2u,
    DISKFS_IMAGE_BYTES = DISKFS_SLOT_SECTORS * FS_DISK_BLOCK_SIZE,
    DISKFS_SUPERBLOCK_SECTORS = 1u
};

struct diskfs_superblock {
    uint32_t signature;
    uint32_t version;
    uint32_t slot_sectors;
    uint32_t generation;
    uint32_t node_count;
    uint32_t checksum;
} __attribute__((packed));

static uint16_t diskfs_slot_a[DISKFS_IMAGE_BYTES / sizeof(uint16_t)];
static uint16_t diskfs_slot_b[DISKFS_IMAGE_BYTES / sizeof(uint16_t)];
static uint32_t diskfs_partition_start;
static uint32_t diskfs_partition_sectors;
static uint32_t diskfs_mounted_partition_start;
static uint32_t diskfs_mounted_partition_sectors;
static uint32_t diskfs_generation;
static uint8_t diskfs_partition_found;
static uint8_t diskfs_mounted;
static uint8_t diskfs_loaded_from_disk;
static uint8_t diskfs_active_slot;

static uint32_t diskfs_read_u32(const uint8_t* bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static int diskfs_find_partition(void) {
    uint16_t mbr_words[FS_DISK_BLOCK_SIZE / sizeof(uint16_t)];
    uint8_t* mbr = (uint8_t*)mbr_words;
    uint32_t capacity = disk_sector_count();
    uint32_t starts[4] = {0u, 0u, 0u, 0u};
    uint32_t sizes[4] = {0u, 0u, 0u, 0u};
    uint8_t types[4] = {0u, 0u, 0u, 0u};
    diskfs_partition_found = 0u;
    if (capacity == 0u || !disk_read_sectors(0u, 1u, mbr_words) ||
        mbr[510] != 0x55u || mbr[511] != 0xAAu) {
        return -1;
    }

    uint32_t found_start = 0u;
    uint32_t found_size = 0u;
    for (size_t i = 0; i < 4u; i++) {
        const uint8_t* entry = mbr + 446u + i * 16u;
        types[i] = entry[4];
        if (types[i] == 0u) {
            continue;
        }

        starts[i] = diskfs_read_u32(entry + 8u);
        sizes[i] = diskfs_read_u32(entry + 12u);
        if (starts[i] == 0u || starts[i] >= capacity ||
            sizes[i] == 0u || sizes[i] > capacity - starts[i]) {
            return -1;
        }
        if (types[i] == DISKFS_MBR_PARTITION_TYPE) {
            if (found_size != 0u) {
                return -1;
            }
            found_start = starts[i];
            found_size = sizes[i];
        }
    }

    if (found_size < DISKFS_REQUIRED_SECTORS ||
        found_start < DISKFS_MIN_PARTITION_LBA ||
        found_start >= capacity || found_size > capacity - found_start) {
        return -1;
    }
    for (size_t i = 0; i < 4u; i++) {
        if (types[i] != 0u && types[i] != DISKFS_MBR_PARTITION_TYPE &&
            found_start < starts[i] + sizes[i] && starts[i] < found_start + found_size) {
            return -1;
        }
    }

    diskfs_partition_start = found_start;
    diskfs_partition_sectors = found_size;
    diskfs_partition_found = 1u;
    return 0;
}

static uint32_t diskfs_checksum(const uint8_t* image) {
    const size_t checksum_start = offsetof(struct diskfs_superblock, checksum);
    uint32_t checksum = 2166136261u;
    for (size_t i = 0; i < DISKFS_IMAGE_BYTES; i++) {
        uint8_t value = (i >= checksum_start && i < checksum_start + sizeof(uint32_t)) ? 0u : image[i];
        checksum = (checksum ^ value) * 16777619u;
    }
    return checksum;
}

static uint32_t diskfs_live_node_count(const struct vfs_snapshot_node* nodes) {
    uint32_t count = 0u;
    for (size_t i = 0; i < VFS_NODE_CAPACITY; i++) {
        if (nodes[i].in_use) {
            count++;
        }
    }
    return count;
}

static int diskfs_image_valid(uint16_t* slot, uint32_t* generation_out) {
    uint8_t* image = (uint8_t*)slot;
    const struct diskfs_superblock* superblock = (const struct diskfs_superblock*)image;
    if (superblock->signature != FS_DISK_SIGNATURE ||
        superblock->version != FS_VERSION ||
        superblock->slot_sectors != DISKFS_SLOT_SECTORS ||
        superblock->node_count == 0u ||
        superblock->node_count > VFS_NODE_CAPACITY ||
        superblock->checksum != diskfs_checksum(image)) {
        return 0;
    }

    const struct vfs_snapshot_node* nodes = (const struct vfs_snapshot_node*)
        (image + DISKFS_SUPERBLOCK_SECTORS * FS_DISK_BLOCK_SIZE);
    if (diskfs_live_node_count(nodes) != superblock->node_count) {
        return 0;
    }
    *generation_out = superblock->generation;
    return 1;
}

static int diskfs_build_image(uint32_t generation) {
    uint8_t* image = (uint8_t*)diskfs_slot_a;
    for (size_t i = 0; i < DISKFS_IMAGE_BYTES; i++) {
        image[i] = 0u;
    }

    struct vfs_snapshot_node* nodes =
        (struct vfs_snapshot_node*)(image + DISKFS_SUPERBLOCK_SECTORS * FS_DISK_BLOCK_SIZE);
    if (vfs_snapshot_export(nodes, VFS_NODE_CAPACITY) != 0) {
        return -1;
    }

    struct diskfs_superblock* superblock = (struct diskfs_superblock*)image;
    superblock->signature = FS_DISK_SIGNATURE;
    superblock->version = FS_VERSION;
    superblock->slot_sectors = DISKFS_SLOT_SECTORS;
    superblock->generation = generation;
    superblock->node_count = diskfs_live_node_count(nodes);
    superblock->checksum = diskfs_checksum(image);
    return 0;
}

static int diskfs_read_slot(uint8_t slot, uint16_t* buffer) {
    uint32_t lba = diskfs_partition_start + (uint32_t)slot * DISKFS_SLOT_SECTORS;
    return disk_read_sectors(lba, DISKFS_SLOT_SECTORS, buffer) ? 0 : -1;
}

static int diskfs_write_slot(uint8_t slot, const uint16_t* buffer) {
    uint32_t lba = diskfs_partition_start + (uint32_t)slot * DISKFS_SLOT_SECTORS;
    return disk_write_sectors(lba, DISKFS_SLOT_SECTORS, buffer) ? 0 : -1;
}

void diskfs_init(void) {
    diskfs_partition_start = 0u;
    diskfs_partition_sectors = 0u;
    diskfs_mounted_partition_start = 0u;
    diskfs_mounted_partition_sectors = 0u;
    diskfs_generation = 0u;
    diskfs_partition_found = 0u;
    diskfs_mounted = 0u;
    diskfs_loaded_from_disk = 0u;
    diskfs_active_slot = 0u;
}

int diskfs_probe(void) {
    diskfs_partition_found = 0u;
    return diskfs_find_partition();
}

int diskfs_mount(void) {
    uint32_t generations[2] = {0u, 0u};
    uint8_t valid[2] = {0u, 0u};
    if (diskfs_find_partition() != 0) {
        return -1;
    }

    if (diskfs_read_slot(0u, diskfs_slot_a) == 0) {
        valid[0] = diskfs_image_valid(diskfs_slot_a, &generations[0]);
    }
    if (diskfs_read_slot(1u, diskfs_slot_b) == 0) {
        valid[1] = diskfs_image_valid(diskfs_slot_b, &generations[1]);
    }
    if (!valid[0] && !valid[1]) {
        return -1;
    }

    uint8_t first = valid[0] && valid[1] &&
                    (int32_t)(generations[1] - generations[0]) > 0 ? 1u : 0u;
    for (uint8_t attempt = 0; attempt < 2u; attempt++) {
        uint8_t slot = attempt == 0u ? first : (uint8_t)(1u - first);
        if (!valid[slot]) {
            continue;
        }
        uint16_t* image = slot == 0u ? diskfs_slot_a : diskfs_slot_b;
        struct vfs_snapshot_node* nodes = (struct vfs_snapshot_node*)
            ((uint8_t*)image + DISKFS_SUPERBLOCK_SECTORS * FS_DISK_BLOCK_SIZE);
        if (vfs_snapshot_import(nodes, VFS_NODE_CAPACITY) == 0) {
            diskfs_active_slot = slot;
            diskfs_generation = generations[slot];
            diskfs_mounted_partition_start = diskfs_partition_start;
            diskfs_mounted_partition_sectors = diskfs_partition_sectors;
            diskfs_mounted = 1u;
            diskfs_loaded_from_disk = 1u;
            fs_current_stats.loaded_from_disk = 1u;
            fs_current_stats.mounted = 1u;
            return 0;
        }
    }
    return -1;
}

int diskfs_format(const char* confirmation) {
    uint32_t old_generation = 0u;
    uint32_t slot_generation = 0u;
    uint8_t old_valid = 0u;
    if (confirmation == 0 || !kernel_streq(confirmation, "iX")) {
        return -1;
    }
    if (diskfs_find_partition() != 0) {
        return -1;
    }

    if (diskfs_read_slot(0u, diskfs_slot_a) == 0) {
        old_valid = diskfs_image_valid(diskfs_slot_a, &old_generation);
    }
    if (diskfs_read_slot(1u, diskfs_slot_b) == 0 &&
        diskfs_image_valid(diskfs_slot_b, &slot_generation) &&
        (!old_valid || (int32_t)(slot_generation - old_generation) > 0)) {
        old_generation = slot_generation;
        old_valid = 1u;
    }

    uint32_t next_generation = old_valid ? old_generation + 1u : 1u;
    if (diskfs_build_image(next_generation) != 0 ||
        diskfs_write_slot(0u, diskfs_slot_a) != 0) {
        return -1;
    }

    diskfs_active_slot = 0u;
    diskfs_generation = next_generation;
    diskfs_mounted_partition_start = diskfs_partition_start;
    diskfs_mounted_partition_sectors = diskfs_partition_sectors;
    diskfs_mounted = 1u;
    diskfs_loaded_from_disk = 0u;
    fs_current_stats.dirty_nodes = 0u;
    fs_current_stats.mounted = 1u;
    fs_current_stats.loaded_from_disk = 0u;

    if (diskfs_write_slot(1u, diskfs_slot_a) != 0) {
        terminal_write("diskfs format: first copy is valid; mirror write failed\n");
        return -1;
    }
    return 0;
}

int diskfs_sync(void) {
    if (!diskfs_mounted || diskfs_find_partition() != 0 ||
        diskfs_partition_start != diskfs_mounted_partition_start ||
        diskfs_partition_sectors != diskfs_mounted_partition_sectors ||
        diskfs_build_image(diskfs_generation + 1u) != 0) {
        return -1;
    }

    uint8_t target = (uint8_t)(1u - diskfs_active_slot);
    if (diskfs_write_slot(target, diskfs_slot_a) != 0) {
        return -1;
    }

    diskfs_active_slot = target;
    diskfs_generation++;
    diskfs_loaded_from_disk = 1u;
    fs_current_stats.dirty_nodes = 0u;
    fs_current_stats.loaded_from_disk = 1u;
    return 0;
}

void diskfs_print_info(void) {
    terminal_write("HDD storage: primary-master ATA, ");
    terminal_write_uint(disk_sector_count());
    terminal_write(" sectors\n");
    if (diskfs_probe() != 0) {
        terminal_write("iX data partition: not found (needs MBR type 0xDA and at least ");
        terminal_write_uint(DISKFS_REQUIRED_SECTORS);
        terminal_write(" sectors)\n");
        terminal_write("No disk sectors were changed.\n");
        return;
    }

    terminal_write("iX data partition: LBA ");
    terminal_write_uint(diskfs_partition_start);
    terminal_write(", sectors ");
    terminal_write_uint(diskfs_partition_sectors);
    terminal_putchar('\n');
    terminal_write("Mounted: ");
    terminal_write(diskfs_mounted ? "yes" : "no");
    terminal_write(", loaded from disk: ");
    terminal_write(diskfs_loaded_from_disk ? "yes" : "no");
    terminal_write(", generation: ");
    terminal_write_uint(diskfs_generation);
    terminal_putchar('\n');
}

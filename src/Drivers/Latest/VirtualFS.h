#ifndef VIRTUAL_FS_H
#define VIRTUAL_FS_H

#include <stddef.h>
#include <stdint.h>

#include "FileSystem.h"

enum {
    VFS_NAME_CAPACITY = FS_NAME_CAPACITY,
    VFS_CONTENT_CAPACITY = FS_CONTENT_CAPACITY,
    VFS_NODE_CAPACITY = FS_NODE_CAPACITY
};

enum vfs_node_type {
    VFS_NODE_DIR = FILESYSTEM_NODE_DIR,
    VFS_NODE_FILE = FILESYSTEM_NODE_FILE,
    VFS_NODE_EXECUTABLE = FILESYSTEM_NODE_EXECUTABLE
};

typedef struct fs_node vfs_node;

struct vfs_snapshot_node {
    uint8_t in_use;
    uint8_t type;
    uint8_t executable;
    uint8_t reserved;
    int32_t parent_index;
    uint32_t content_length;
    char name[VFS_NAME_CAPACITY];
    char content[VFS_CONTENT_CAPACITY];
} __attribute__((packed));

void vfs_init(void);
int vfs_snapshot_export(struct vfs_snapshot_node* nodes, size_t capacity);
int vfs_snapshot_import(const struct vfs_snapshot_node* nodes, size_t count);
int vfs_lookup(const char* path);
int vfs_create_dir(const char* path);
int vfs_create_file(const char* path);
int vfs_write(const char* path, const char* content);
const char* vfs_read(const char* path);
size_t vfs_list_children(const char* path, int* node_indexes, size_t capacity);
int vfs_remove(const char* path);
int vfs_mark_executable(const char* path);
const struct fs_node* vfs_get_node(int index);
const char* vfs_node_type_name(uint8_t type);
int vfs_normalize_path(const char* path, char* output, size_t output_capacity);

#endif
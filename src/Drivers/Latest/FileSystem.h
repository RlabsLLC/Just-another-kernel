#ifndef FILE_SYSTEM_H
#define FILE_SYSTEM_H

#include <stddef.h>
#include <stdint.h>

enum {
    FS_NAME_CAPACITY = 64,
    FS_CONTENT_CAPACITY = 1024,
    FS_NODE_CAPACITY = 64
};

enum filesystem_node_type {
    FILESYSTEM_NODE_DIR = 0,
    FILESYSTEM_NODE_FILE = 1,
    FILESYSTEM_NODE_EXECUTABLE = 2
};

struct fs_node {
    char name[FS_NAME_CAPACITY];
    uint8_t type;
    uint8_t in_use;
    uint8_t executable;
    uint8_t reserved;
    int parent_index;
    int first_child_index;
    int next_sibling_index;
    size_t content_length;
    char content[FS_CONTENT_CAPACITY];
};

struct filesystem_operations {
    int (*initialize)(void);
    int (*lookup)(const char* path);
    int (*create_dir)(const char* path);
    int (*create_file)(const char* path);
    int (*write)(const char* path, const char* content);
    const char* (*read)(const char* path);
    size_t (*list_children)(const char* path, int* indexes, size_t capacity);
    int (*remove)(const char* path);
    int (*mark_executable)(const char* path);
    const struct fs_node* (*get_node)(int index);
    const char* (*node_type_name)(uint8_t type);
};

int filesystem_mount_root(const struct filesystem_operations* operations);
int filesystem_init(void);
int filesystem_lookup(const char* path);
int filesystem_create_dir(const char* path);
int filesystem_create_file(const char* path);
int filesystem_write(const char* path, const char* content);
const char* filesystem_read(const char* path);
size_t filesystem_list_children(const char* path, int* indexes, size_t capacity);
int filesystem_remove(const char* path);
int filesystem_mark_executable(const char* path);
const struct fs_node* filesystem_get_node(int index);
const char* filesystem_node_type_name(uint8_t type);

#endif

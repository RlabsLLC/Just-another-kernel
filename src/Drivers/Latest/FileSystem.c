#include "FileSystem.h"
#include "VirtualFS.h"

static int ram_filesystem_initialize(void) {
    vfs_init();
    return 0;
}

static const struct filesystem_operations ram_filesystem_operations = {
    ram_filesystem_initialize,
    vfs_lookup,
    vfs_create_dir,
    vfs_create_file,
    vfs_write,
    vfs_read,
    vfs_list_children,
    vfs_remove,
    vfs_mark_executable,
    vfs_get_node,
    vfs_node_type_name
};

static const struct filesystem_operations* root_filesystem;

int filesystem_mount_root(const struct filesystem_operations* operations) {
    if (operations == 0 || operations->initialize == 0 || operations->lookup == 0 ||
        operations->create_dir == 0 || operations->create_file == 0 ||
        operations->write == 0 || operations->read == 0 ||
        operations->list_children == 0 || operations->remove == 0 ||
        operations->mark_executable == 0 || operations->get_node == 0 ||
        operations->node_type_name == 0) {
        return -1;
    }

    const struct filesystem_operations* previous_root = root_filesystem;
    root_filesystem = operations;
    if (operations->initialize() != 0) {
        root_filesystem = previous_root;
        return -1;
    }
    return 0;
}

int filesystem_init(void) {
    return filesystem_mount_root(&ram_filesystem_operations);
}

int filesystem_lookup(const char* path) {
    return root_filesystem == 0 ? -1 : root_filesystem->lookup(path);
}

int filesystem_create_dir(const char* path) {
    return root_filesystem == 0 ? -1 : root_filesystem->create_dir(path);
}

int filesystem_create_file(const char* path) {
    return root_filesystem == 0 ? -1 : root_filesystem->create_file(path);
}

int filesystem_write(const char* path, const char* content) {
    return root_filesystem == 0 ? -1 : root_filesystem->write(path, content);
}

const char* filesystem_read(const char* path) {
    return root_filesystem == 0 ? 0 : root_filesystem->read(path);
}

size_t filesystem_list_children(const char* path, int* indexes, size_t capacity) {
    return root_filesystem == 0 ? 0u :
        root_filesystem->list_children(path, indexes, capacity);
}

int filesystem_remove(const char* path) {
    return root_filesystem == 0 ? -1 : root_filesystem->remove(path);
}

int filesystem_mark_executable(const char* path) {
    return root_filesystem == 0 ? -1 : root_filesystem->mark_executable(path);
}

const struct fs_node* filesystem_get_node(int index) {
    return root_filesystem == 0 ? 0 : root_filesystem->get_node(index);
}

const char* filesystem_node_type_name(uint8_t type) {
    return root_filesystem == 0 ? "unknown" :
        root_filesystem->node_type_name(type);
}

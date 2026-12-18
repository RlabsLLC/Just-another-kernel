#include <stddef.h>
#include <stdint.h>

#include "../../kernel/kernel_utils.h"
#include "../DriverState.h"
#include "TerminalDriver.h"
#include "VirtualFS.h"

static struct fs_node vfs_nodes[VFS_NODE_CAPACITY];
static int vfs_root_index;
struct fs_stats fs_current_stats;

static void vfs_stats_refresh(void) {
    uint32_t used_nodes = 0u;
    uint32_t used_names = 0u;
    uint32_t used_data_bytes = 0u;

    for (size_t i = 0; i < VFS_NODE_CAPACITY; i++) {
        if (!vfs_nodes[i].in_use) {
            continue;
        }
        used_nodes++;
        used_names++;
        if (vfs_nodes[i].type != VFS_NODE_DIR) {
            used_data_bytes += (uint32_t)vfs_nodes[i].content_length;
        }
    }

    fs_current_stats.total_blocks = FS_TOTAL_BLOCKS;
    fs_current_stats.meta_blocks = FS_META_BLOCKS;
    fs_current_stats.data_blocks = FS_DATA_BLOCKS;
    fs_current_stats.used_nodes = used_nodes;
    fs_current_stats.used_names = used_names;
    fs_current_stats.used_data_bytes = used_data_bytes;
    fs_current_stats.free_nodes = (uint32_t)(VFS_NODE_CAPACITY - used_nodes);
    fs_current_stats.dirty_nodes = 1u;
}

static size_t vfs_copy_token(char* output, size_t capacity, const char* start) {
    size_t length = 0;
    while (start[length] != '\0' && start[length] != '/' && length + 1 < capacity) {
        output[length] = start[length];
        length++;
    }
    output[length] = '\0';
    return length;
}

static int vfs_find_free_node(void) {
    for (int i = 0; i < (int)VFS_NODE_CAPACITY; i++) {
        if (!vfs_nodes[i].in_use) {
            return i;
        }
    }

    return -1;
}

static int vfs_find_child(int parent_index, const char* name) {
    int child = vfs_nodes[parent_index].first_child_index;
    while (child >= 0) {
        if (vfs_nodes[child].in_use && kernel_streq(vfs_nodes[child].name, name)) {
            return child;
        }
        child = vfs_nodes[child].next_sibling_index;
    }

    return -1;
}

static int vfs_create_node(const char* name, uint8_t type, int parent_index) {
    if (name[0] == '\0') {
        return -1;
    }

    int free_index = vfs_find_free_node();
    if (free_index < 0) {
        return -1;
    }

    size_t i = 0;
    while (name[i] != '\0' && i + 1 < VFS_NAME_CAPACITY) {
        vfs_nodes[free_index].name[i] = name[i];
        i++;
    }
    vfs_nodes[free_index].name[i] = '\0';
    vfs_nodes[free_index].type = type;
    vfs_nodes[free_index].in_use = 1;
    vfs_nodes[free_index].executable = (type == VFS_NODE_EXECUTABLE) ? 1u : 0u;
    vfs_nodes[free_index].parent_index = parent_index;
    vfs_nodes[free_index].first_child_index = -1;
    vfs_nodes[free_index].next_sibling_index = vfs_nodes[parent_index].first_child_index;
    vfs_nodes[parent_index].first_child_index = free_index;
    vfs_nodes[free_index].content_length = 0;
    vfs_nodes[free_index].content[0] = '\0';
    return free_index;
}

static int vfs_resolve_parent(const char* path, char* leaf_name, size_t leaf_capacity) {
    char normalized[VFS_NAME_CAPACITY * 4];
    if (vfs_normalize_path(path, normalized, sizeof(normalized)) != 0) {
        return -1;
    }

    if (kernel_streq(normalized, "/")) {
        leaf_name[0] = '\0';
        return vfs_root_index;
    }

    int current = vfs_root_index;
    const char* cursor = normalized + 1;
    while (*cursor != '\0') {
        char part[VFS_NAME_CAPACITY];
        size_t part_length = vfs_copy_token(part, sizeof(part), cursor);
        const char* next = cursor + part_length;
        while (*next == '/') {
            next++;
        }

        if (*next == '\0') {
            size_t i = 0;
            while (part[i] != '\0' && i + 1 < leaf_capacity) {
                leaf_name[i] = part[i];
                i++;
            }
            leaf_name[i] = '\0';
            return current;
        }

        int child = vfs_find_child(current, part);
        if (child < 0 || vfs_nodes[child].type != VFS_NODE_DIR) {
            return -1;
        }
        current = child;
        cursor = next;
    }

    return -1;
}

void vfs_init(void) {
    for (int i = 0; i < (int)VFS_NODE_CAPACITY; i++) {
        vfs_nodes[i].in_use = 0;
        vfs_nodes[i].name[0] = '\0';
        vfs_nodes[i].content[0] = '\0';
        vfs_nodes[i].content_length = 0;
        vfs_nodes[i].first_child_index = -1;
        vfs_nodes[i].next_sibling_index = -1;
        vfs_nodes[i].parent_index = -1;
        vfs_nodes[i].type = VFS_NODE_DIR;
        vfs_nodes[i].executable = 0;
    }

    vfs_root_index = 0;
    vfs_nodes[vfs_root_index].in_use = 1;
    vfs_nodes[vfs_root_index].type = VFS_NODE_DIR;
    vfs_nodes[vfs_root_index].name[0] = '/';
    vfs_nodes[vfs_root_index].name[1] = '\0';
    vfs_nodes[vfs_root_index].parent_index = -1;
    vfs_nodes[vfs_root_index].first_child_index = -1;
    vfs_nodes[vfs_root_index].next_sibling_index = -1;
    vfs_stats_refresh();
    fs_current_stats.loaded_from_disk = 0u;
    fs_current_stats.mounted = 1u;
}

int vfs_normalize_path(const char* path, char* output, size_t output_capacity) {
    if (path == 0 || output == 0 || output_capacity < 2) {
        return -1;
    }

    size_t out = 0;
    size_t i = 0;
    if (path[0] != '/') {
        output[out++] = '/';
    }

    while (path[i] != '\0') {
        if (path[i] == '/') {
            while (path[i] == '/') {
                i++;
            }
            if (path[i] == '\0') {
                break;
            }
            if (out > 0 && output[out - 1] != '/') {
                if (out + 1 >= output_capacity) {
                    return -1;
                }
                output[out++] = '/';
            }
            continue;
        }

        if (out + 1 >= output_capacity) {
            return -1;
        }
        output[out++] = path[i++];
    }

    if (out == 0) {
        output[out++] = '/';
    }

    if (out > 1 && output[out - 1] == '/') {
        out--;
    }

    output[out] = '\0';
    return 0;
}

int vfs_lookup(const char* path) {
    char leaf[VFS_NAME_CAPACITY];
    int parent = vfs_resolve_parent(path, leaf, sizeof(leaf));
    if (parent < 0) {
        return -1;
    }

    if (leaf[0] == '\0') {
        return parent;
    }

    return vfs_find_child(parent, leaf);
}

const struct fs_node* vfs_get_node(int index) {
    if (index < 0 || index >= (int)VFS_NODE_CAPACITY || !vfs_nodes[index].in_use) {
        return 0;
    }

    return &vfs_nodes[index];
}

int vfs_create_dir(const char* path) {
    char leaf[VFS_NAME_CAPACITY];
    int parent = vfs_resolve_parent(path, leaf, sizeof(leaf));
    if (parent < 0 || leaf[0] == '\0') {
        return -1;
    }

    if (vfs_find_child(parent, leaf) >= 0) {
        return -1;
    }

    int result = vfs_create_node(leaf, VFS_NODE_DIR, parent);
    vfs_stats_refresh();
    return result;
}

int vfs_create_file(const char* path) {
    char leaf[VFS_NAME_CAPACITY];
    int parent = vfs_resolve_parent(path, leaf, sizeof(leaf));
    if (parent < 0 || leaf[0] == '\0') {
        return -1;
    }

    int existing = vfs_find_child(parent, leaf);
    if (existing >= 0) {
        if (vfs_nodes[existing].type == VFS_NODE_DIR) {
            return -1;
        }
        return existing;
    }

    int result = vfs_create_node(leaf, VFS_NODE_FILE, parent);
    vfs_stats_refresh();
    return result;
}

int vfs_mark_executable(const char* path) {
    int index = vfs_lookup(path);
    if (index < 0) {
        index = vfs_create_file(path);
    }

    if (index < 0 || vfs_nodes[index].type == VFS_NODE_DIR) {
        return -1;
    }

    vfs_nodes[index].type = VFS_NODE_EXECUTABLE;
    vfs_nodes[index].executable = 1u;
    vfs_stats_refresh();
    return index;
}

int vfs_write(const char* path, const char* content) {
    if (content == 0) {
        content = "";
    }

    int index = vfs_create_file(path);
    if (index < 0) {
        return -1;
    }

    size_t i = 0;
    while (content[i] != '\0' && i + 1 < VFS_CONTENT_CAPACITY) {
        vfs_nodes[index].content[i] = content[i];
        i++;
    }
    vfs_nodes[index].content[i] = '\0';
    vfs_nodes[index].content_length = i;
    vfs_stats_refresh();
    return index;
}

const char* vfs_read(const char* path) {
    int index = vfs_lookup(path);
    if (index < 0 || vfs_nodes[index].type == VFS_NODE_DIR) {
        return 0;
    }

    return vfs_nodes[index].content;
}

size_t vfs_list_children(const char* path, int* node_indexes, size_t capacity) {
    int index = vfs_lookup(path);
    if (index < 0 || vfs_nodes[index].type != VFS_NODE_DIR) {
        return 0;
    }

    size_t count = 0;
    int child = vfs_nodes[index].first_child_index;
    while (child >= 0) {
        if (node_indexes != 0 && count < capacity) {
            node_indexes[count] = child;
        }
        count++;
        child = vfs_nodes[child].next_sibling_index;
    }

    return count;
}

static void vfs_detach_from_parent(int index) {
    int parent = vfs_nodes[index].parent_index;
    if (parent < 0) {
        return;
    }

    int* link = &vfs_nodes[parent].first_child_index;
    while (*link >= 0) {
        if (*link == index) {
            *link = vfs_nodes[index].next_sibling_index;
            return;
        }
        link = &vfs_nodes[*link].next_sibling_index;
    }
}

static void vfs_clear_subtree(int index) {
    int child = vfs_nodes[index].first_child_index;
    while (child >= 0) {
        int next = vfs_nodes[child].next_sibling_index;
        vfs_clear_subtree(child);
        child = next;
    }

    vfs_nodes[index].in_use = 0;
    vfs_nodes[index].name[0] = '\0';
    vfs_nodes[index].content[0] = '\0';
    vfs_nodes[index].content_length = 0;
    vfs_nodes[index].first_child_index = -1;
    vfs_nodes[index].next_sibling_index = -1;
    vfs_nodes[index].parent_index = -1;
    vfs_nodes[index].type = VFS_NODE_DIR;
    vfs_nodes[index].executable = 0;
}

int vfs_remove(const char* path) {
    int index = vfs_lookup(path);
    if (index <= 0) {
        return -1;
    }

    vfs_detach_from_parent(index);
    vfs_clear_subtree(index);
    vfs_stats_refresh();
    return 0;
}

static size_t vfs_bounded_length(const char* text, size_t capacity) {
    size_t length = 0;
    while (length < capacity && text[length] != '\0') {
        length++;
    }
    return length;
}

int vfs_snapshot_export(struct vfs_snapshot_node* nodes, size_t capacity) {
    if (nodes == 0 || capacity < VFS_NODE_CAPACITY) {
        return -1;
    }

    for (size_t i = 0; i < VFS_NODE_CAPACITY; i++) {
        const struct fs_node* source = &vfs_nodes[i];
        struct vfs_snapshot_node* target = &nodes[i];
        target->in_use = source->in_use;
        target->type = source->type;
        target->executable = source->executable;
        target->reserved = 0u;
        target->parent_index = source->parent_index;
        target->content_length = (uint32_t)source->content_length;
        for (size_t j = 0; j < VFS_NAME_CAPACITY; j++) {
            target->name[j] = '\0';
        }
        for (size_t j = 0; j < VFS_CONTENT_CAPACITY; j++) {
            target->content[j] = '\0';
        }
        for (size_t j = 0; j + 1u < VFS_NAME_CAPACITY && source->name[j] != '\0'; j++) {
            target->name[j] = source->name[j];
        }
        size_t content_length = source->content_length;
        if (content_length >= VFS_CONTENT_CAPACITY) {
            return -1;
        }
        for (size_t j = 0; j < content_length; j++) {
            target->content[j] = source->content[j];
        }
    }
    return 0;
}

int vfs_snapshot_import(const struct vfs_snapshot_node* nodes, size_t count) {
    if (nodes == 0 || count != VFS_NODE_CAPACITY ||
        !nodes[0].in_use || nodes[0].in_use != 1u ||
        nodes[0].type != VFS_NODE_DIR || nodes[0].parent_index != -1 ||
        vfs_bounded_length(nodes[0].name, VFS_NAME_CAPACITY) != 1u ||
        nodes[0].name[0] != '/' || nodes[0].content_length != 0u) {
        return -1;
    }

    for (size_t i = 0; i < VFS_NODE_CAPACITY; i++) {
        const struct vfs_snapshot_node* node = &nodes[i];
        if (!node->in_use) {
            continue;
        }
        if (node->in_use != 1u || node->type > VFS_NODE_EXECUTABLE ||
            node->executable > 1u || node->content_length >= VFS_CONTENT_CAPACITY ||
            vfs_bounded_length(node->name, VFS_NAME_CAPACITY) == VFS_NAME_CAPACITY ||
            vfs_bounded_length(node->content, VFS_CONTENT_CAPACITY) == VFS_CONTENT_CAPACITY ||
            node->content[node->content_length] != '\0') {
            return -1;
        }
        if (i != 0) {
            size_t name_length = vfs_bounded_length(node->name, VFS_NAME_CAPACITY);
            if (node->parent_index < 0 || node->parent_index >= (int32_t)VFS_NODE_CAPACITY ||
                !nodes[node->parent_index].in_use || nodes[node->parent_index].type != VFS_NODE_DIR ||
                name_length == 0u) {
                return -1;
            }
            for (size_t j = 0; j < name_length; j++) {
                if (node->name[j] == '/') {
                    return -1;
                }
            }
            for (size_t j = 1; j < i; j++) {
                if (nodes[j].in_use && nodes[j].parent_index == node->parent_index &&
                    kernel_streq(nodes[j].name, node->name)) {
                    return -1;
                }
            }

            int32_t ancestor = node->parent_index;
            size_t depth = 0;
            while (ancestor > 0 && depth++ < VFS_NODE_CAPACITY) {
                if (ancestor >= (int32_t)VFS_NODE_CAPACITY || !nodes[ancestor].in_use) {
                    return -1;
                }
                ancestor = nodes[ancestor].parent_index;
            }
            if (ancestor != 0) {
                return -1;
            }
        }
    }

    vfs_init();
    for (size_t i = 0; i < VFS_NODE_CAPACITY; i++) {
        const struct vfs_snapshot_node* source = &nodes[i];
        struct fs_node* target = &vfs_nodes[i];
        target->in_use = source->in_use;
        target->type = source->type;
        target->executable = source->executable;
        target->parent_index = source->parent_index;
        target->first_child_index = -1;
        target->next_sibling_index = -1;
        target->content_length = source->content_length;
        for (size_t j = 0; j < VFS_NAME_CAPACITY; j++) {
            target->name[j] = source->name[j];
        }
        for (size_t j = 0; j < VFS_CONTENT_CAPACITY; j++) {
            target->content[j] = source->content[j];
        }
    }
    vfs_root_index = 0;
    for (size_t i = 1; i < VFS_NODE_CAPACITY; i++) {
        if (!vfs_nodes[i].in_use) {
            continue;
        }
        int parent = vfs_nodes[i].parent_index;
        vfs_nodes[i].next_sibling_index = vfs_nodes[parent].first_child_index;
        vfs_nodes[parent].first_child_index = (int)i;
    }
    vfs_stats_refresh();
    fs_current_stats.dirty_nodes = 0u;
    return 0;
}

const char* vfs_node_type_name(uint8_t type) {
    switch (type) {
        case VFS_NODE_DIR: return "directory";
        case VFS_NODE_FILE: return "file";
        case VFS_NODE_EXECUTABLE: return "executable";
        default: return "unknown";
    }
}
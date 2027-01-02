#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "vfs_internal.h"

static uint64_t vfs_timestamp(void)
{
    time_t now = time(NULL);
    if (now == (time_t)-1) {
        return 0;
    }
    if ((uint64_t)now > UINT64_MAX) {
        return 0;
    }
    return (uint64_t)now;
}

void vfs_state_initialize(VfsState *state, uint64_t timestamp)
{
    if (state == NULL) {
        return;
    }
    memset(state, 0, sizeof(*state));
    for (uint16_t record = 0;
         record < SHADOW_VFS_RECORD_CAPACITY;
         record++) {
        state->nodes[record].first_block = VFS_NO_BLOCK;
    }
    state->nodes[VFS_ROOT_RECORD_ID].used = 1;
    state->nodes[VFS_ROOT_RECORD_ID].type = VFS_INTERNAL_DIRECTORY;
    state->nodes[VFS_ROOT_RECORD_ID].parent_id = VFS_ROOT_RECORD_ID;
    state->nodes[VFS_ROOT_RECORD_ID].first_block = VFS_NO_BLOCK;
    state->nodes[VFS_ROOT_RECORD_ID].created_at = timestamp;
    state->nodes[VFS_ROOT_RECORD_ID].modified_at = timestamp;
    strcpy(state->nodes[VFS_ROOT_RECORD_ID].name, "/");
    for (size_t block = 0; block < SHADOW_VFS_BLOCK_COUNT; block++) {
        state->next_block[block] = VFS_NO_BLOCK;
    }
}

static int name_is_valid(const char *name)
{
    size_t length;
    if (name == NULL) {
        return 0;
    }
    length = strlen(name);
    if (length == 0 || length > SHADOW_VFS_NAME_MAX) {
        return 0;
    }
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0
        || strcmp(name, "/") == 0) {
        return 0;
    }
    for (size_t index = 0; index < length; index++) {
        unsigned char character = (unsigned char)name[index];
        if (character == '/' || character == '\\'
            || character < 32U || character == 127U) {
            return 0;
        }
    }
    return 1;
}

static int name_storage_is_canonical(const char *name)
{
    const char *terminator;
    if (name == NULL) {
        return 0;
    }
    terminator = (const char *)memchr(name, '\0', SHADOW_VFS_NAME_MAX + 1U);
    if (terminator == NULL) {
        return 0;
    }
    for (const char *tail = terminator + 1;
         tail < name + SHADOW_VFS_NAME_MAX + 1U;
         tail++) {
        if (*tail != '\0') {
            return 0;
        }
    }
    return 1;
}

static VfsResult find_record(const VfsState *state,
                             uint16_t parent,
                             const char *name,
                             uint16_t *record)
{
    if (record == NULL || name == NULL
        || parent >= SHADOW_VFS_RECORD_CAPACITY) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    for (uint16_t index = 0; index < SHADOW_VFS_RECORD_CAPACITY; index++) {
        if (state->nodes[index].used
            && state->nodes[index].parent_id == parent
            && strcmp(state->nodes[index].name, name) == 0) {
            *record = index;
            return VFS_RESULT_OK;
        }
    }
    return VFS_RESULT_NOT_FOUND;
}

static VfsResult resolve_path(const VirtualFileSystemManager *manager,
                              const VfsState *state,
                              const char *path,
                              uint16_t *result,
                              uint16_t *resolved_parent,
                              char *leaf,
                              size_t leaf_capacity);

static VfsResult resolve_internal(const VfsState *state,
                                  uint16_t start,
                                  char *components,
                                  uint16_t *result,
                                  uint16_t *resolved_parent,
                                  char *leaf,
                                  size_t leaf_capacity)
{
    char *cursor = components;
    uint16_t current = start;
    uint16_t parent = VFS_ROOT_RECORD_ID;
    size_t depth = 0;

    while (*cursor != '\0') {
        char *component;
        while (*cursor == '/') {
            cursor++;
        }
        if (*cursor == '\0') {
            break;
        }
        component = cursor;
        while (*cursor != '\0' && *cursor != '/') {
            cursor++;
        }
        if (*cursor == '/') {
            *cursor++ = '\0';
        } else {
            *cursor = '\0';
        }
        if (depth >= SHADOW_VFS_DIRECTORY_DEPTH_MAX
            && strcmp(component, ".") != 0
            && strcmp(component, "..") != 0) {
            return VFS_RESULT_DEPTH_LIMIT;
        }
        if (strcmp(component, ".") == 0) {
            continue;
        }
        if (strcmp(component, "..") == 0) {
            if (current == VFS_ROOT_RECORD_ID) {
                return VFS_RESULT_INVALID_PATH;
            }
            if (!state->nodes[current].used
                || state->nodes[current].type != VFS_INTERNAL_DIRECTORY) {
                return VFS_RESULT_NOT_DIRECTORY;
            }
            current = state->nodes[current].parent_id;
            depth = depth > 0 ? depth - 1 : 0;
            continue;
        }
        if (!name_is_valid(component)) {
            return VFS_RESULT_INVALID_NAME;
        }
        if (state->nodes[current].type != VFS_INTERNAL_DIRECTORY) {
            return VFS_RESULT_NOT_DIRECTORY;
        }
        parent = current;
        {
            VfsResult found = find_record(state, current, component, &current);
            if (found != VFS_RESULT_OK) {
                if (*cursor == '\0' && leaf != NULL) {
                    if (leaf_capacity == 0
                        || strlen(component) + 1U > leaf_capacity) {
                        return VFS_RESULT_NAME_TOO_LONG;
                    }
                    strcpy(leaf, component);
                    if (resolved_parent != NULL) {
                        *resolved_parent = parent;
                    }
                    return VFS_RESULT_NOT_FOUND;
                }
                return found;
            }
        }
        depth++;
    }
    if (result != NULL) {
        *result = current;
    }
    if (leaf != NULL) {
        leaf[0] = '\0';
    }
    if (resolved_parent != NULL) {
        *resolved_parent = parent;
    }
    return VFS_RESULT_OK;
}

static VfsResult resolve_path(const VirtualFileSystemManager *manager,
                              const VfsState *state,
                              const char *path,
                              uint16_t *result,
                              uint16_t *resolved_parent,
                              char *leaf,
                              size_t leaf_capacity)
{
    char normalized[VFS_IMAGE_HEADER_SIZE + SHADOW_VFS_PATH_MAX + 1U];
    size_t length;
    uint16_t start;

    if (manager == NULL || state == NULL || path == NULL || path[0] == '\0') {
        return VFS_RESULT_INVALID_PATH;
    }
    length = strlen(path);
    if (length > SHADOW_VFS_PATH_MAX) {
        return VFS_RESULT_PATH_TOO_LONG;
    }
    if (path[0] == '/') {
        start = VFS_ROOT_RECORD_ID;
    } else {
        start = manager->current_directory;
    }
    memset(normalized, 0, sizeof(normalized));
    memcpy(normalized, path, length + 1U);
    {
        VfsResult resolved =
            resolve_internal(state, start, normalized, result,
                             resolved_parent, leaf, leaf_capacity);
        if (resolved == VFS_RESULT_OK
            && length > 0 && path[length - 1U] == '/'
            && result != NULL
            && state->nodes[*result].type != VFS_INTERNAL_DIRECTORY) {
            return VFS_RESULT_NOT_DIRECTORY;
        }
        return resolved;
    }
}

VfsResult vfs_state_validate(const VfsState *state)
{
    uint8_t owned[VFS_BITMAP_SIZE];
    uint16_t record;
    const VfsNode *root;

    if (state == NULL) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    memset(owned, 0, sizeof(owned));
    root = &state->nodes[VFS_ROOT_RECORD_ID];
    if (!name_storage_is_canonical(root->name)
        || root->used != 1
        || root->type != VFS_INTERNAL_DIRECTORY
        || root->parent_id != VFS_ROOT_RECORD_ID
        || root->first_block != VFS_NO_BLOCK
        || root->size_bytes != 0
        || root->reserved != 0
        || strcmp(root->name, "/") != 0) {
        return VFS_RESULT_CORRUPT;
    }
    for (record = 0; record < SHADOW_VFS_RECORD_CAPACITY; record++) {
        const VfsNode *node = &state->nodes[record];
        if (!node->used) {
            if (node->type != 0 || node->parent_id != 0
                || node->first_block != VFS_NO_BLOCK
                || node->size_bytes != 0
                || node->created_at != 0 || node->modified_at != 0
                || node->reserved != 0
                || !name_storage_is_canonical(node->name)
                || node->name[0] != '\0') {
                return VFS_RESULT_CORRUPT;
            }
            continue;
        }
        if (record == VFS_ROOT_RECORD_ID) {
            continue;
        }
        if (node->parent_id >= SHADOW_VFS_RECORD_CAPACITY
            || !state->nodes[node->parent_id].used
            || state->nodes[node->parent_id].type != VFS_INTERNAL_DIRECTORY) {
            return VFS_RESULT_CORRUPT;
        }
        if (!name_storage_is_canonical(node->name)
            || !name_is_valid(node->name)) {
            return VFS_RESULT_CORRUPT;
        }
        if (node->type != VFS_INTERNAL_FILE
            && node->type != VFS_INTERNAL_DIRECTORY) {
            return VFS_RESULT_CORRUPT;
        }
        if (node->reserved != 0) {
            return VFS_RESULT_CORRUPT;
        }
        for (uint16_t sibling = 0; sibling < SHADOW_VFS_RECORD_CAPACITY;
             sibling++) {
            const VfsNode *candidate = &state->nodes[sibling];
            if (candidate != node && candidate->used
                && candidate->parent_id == node->parent_id
                && strcmp(candidate->name, node->name) == 0) {
                return VFS_RESULT_CORRUPT;
            }
        }
        {
            uint16_t ancestor = record;
            uint8_t ancestors[VFS_BITMAP_SIZE] = {0};
            size_t depth = 0;
            while (ancestor != VFS_ROOT_RECORD_ID) {
                uint16_t parent;
                uint8_t mask;
                if (ancestor >= SHADOW_VFS_RECORD_CAPACITY
                    || depth >= SHADOW_VFS_DIRECTORY_DEPTH_MAX
                    || !state->nodes[ancestor].used) {
                    return VFS_RESULT_CORRUPT;
                }
                mask = (uint8_t)(1U << (ancestor % 8U));
                if ((ancestors[ancestor / 8U] & mask) != 0) {
                    return VFS_RESULT_CORRUPT;
                }
                ancestors[ancestor / 8U] |= mask;
                if (depth > 0
                    && state->nodes[ancestor].type
                           != VFS_INTERNAL_DIRECTORY) {
                    return VFS_RESULT_CORRUPT;
                }
                parent = state->nodes[ancestor].parent_id;
                if (parent >= SHADOW_VFS_RECORD_CAPACITY
                    || !state->nodes[parent].used) {
                    return VFS_RESULT_CORRUPT;
                }
                if (parent != VFS_ROOT_RECORD_ID
                    && state->nodes[parent].type
                           != VFS_INTERNAL_DIRECTORY) {
                    return VFS_RESULT_CORRUPT;
                }
                ancestor = parent;
                depth++;
            }
        }
        if (node->type == VFS_INTERNAL_DIRECTORY) {
            if (node->size_bytes != 0 || node->first_block != VFS_NO_BLOCK) {
                return VFS_RESULT_CORRUPT;
            }
        } else {
            uint16_t current = node->first_block;
            uint64_t actual_blocks = 0;
            uint8_t chain_visited[VFS_BITMAP_SIZE];
            memset(chain_visited, 0, sizeof(chain_visited));
            if (node->size_bytes == 0) {
                if (current != VFS_NO_BLOCK) {
                    return VFS_RESULT_CORRUPT;
                }
            } else if (node->size_bytes > SHADOW_VFS_CAPACITY_BYTES) {
                return VFS_RESULT_CORRUPT;
            }
            while (current != VFS_NO_BLOCK) {
                uint8_t mask;
                if (current >= SHADOW_VFS_BLOCK_COUNT
                    || actual_blocks >= SHADOW_VFS_BLOCK_COUNT) {
                    return VFS_RESULT_CORRUPT;
                }
                mask = (uint8_t)(1U << (current % 8U));
                if (!vfs_block_is_allocated(state, current)
                    || (chain_visited[current / 8U] & mask) != 0
                    || (owned[current / 8U] & mask) != 0) {
                    return VFS_RESULT_CORRUPT;
                }
                chain_visited[current / 8U] |= mask;
                owned[current / 8U] |= mask;
                actual_blocks++;
                current = state->next_block[current];
            }
            {
                uint64_t required_blocks =
                    (node->size_bytes + SHADOW_VFS_BLOCK_SIZE_BYTES - 1U)
                    / SHADOW_VFS_BLOCK_SIZE_BYTES;
                if (actual_blocks != required_blocks) {
                    return VFS_RESULT_CORRUPT;
                }
            }
        }
    }
    for (uint16_t block = 0; block < SHADOW_VFS_BLOCK_COUNT; block++) {
        uint8_t mask = (uint8_t)(1U << (block % 8U));
        int allocated = vfs_block_is_allocated(state, block);
        int belongs_to_file =
            (owned[block / 8U] & mask) != 0;
        if (allocated != belongs_to_file) {
            return VFS_RESULT_CORRUPT;
        }
    }
    return VFS_RESULT_OK;
}

int vfs_state_equal(const VfsState *left, const VfsState *right)
{
    return left != NULL && right != NULL
        && memcmp(left, right, sizeof(*left)) == 0;
}

static VfsResult allocate_record(VfsState *state, uint16_t *record)
{
    for (uint16_t index = 1; index < SHADOW_VFS_RECORD_CAPACITY; index++) {
        if (!state->nodes[index].used) {
            *record = index;
            state->nodes[index].first_block = VFS_NO_BLOCK;
            return VFS_RESULT_OK;
        }
    }
    return VFS_RESULT_METADATA_FULL;
}

static VfsResult create_object(VirtualFileSystemManager *manager,
                               const char *path,
                               VfsInternalObjectType type)
{
    uint16_t parent;
    uint16_t existing;
    char leaf[SHADOW_VFS_NAME_MAX + 1U];
    VfsResult result;
    uint16_t record;
    uint64_t timestamp;

    if (manager == NULL || !manager->initialized
        || path == NULL || path[0] == '\0') {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    if (type == VFS_INTERNAL_FILE && path[strlen(path) - 1U] == '/') {
        return VFS_RESULT_NOT_DIRECTORY;
    }
    memcpy(manager->staging, manager->active, sizeof(VfsState));
    result = resolve_path(manager, manager->staging, path, &existing,
                          &parent, leaf, sizeof(leaf));
    if (result == VFS_RESULT_OK) {
        return VFS_RESULT_ALREADY_EXISTS;
    }
    if (result != VFS_RESULT_NOT_FOUND) {
        return result;
    }
    if (leaf[0] == '\0' || !name_is_valid(leaf)
        || parent >= SHADOW_VFS_RECORD_CAPACITY
        || !manager->staging->nodes[parent].used
        || manager->staging->nodes[parent].type != VFS_INTERNAL_DIRECTORY) {
        return VFS_RESULT_INVALID_PATH;
    }
    result = allocate_record(manager->staging, &record);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    timestamp = vfs_timestamp();
    if (timestamp == 0) {
        return VFS_RESULT_CLOCK_FAILURE;
    }
    memset(&manager->staging->nodes[record], 0, sizeof(VfsNode));
    manager->staging->nodes[record].used = 1;
    manager->staging->nodes[record].type = (uint8_t)type;
    manager->staging->nodes[record].parent_id = parent;
    manager->staging->nodes[record].first_block = VFS_NO_BLOCK;
    manager->staging->nodes[record].created_at = timestamp;
    manager->staging->nodes[record].modified_at = timestamp;
    strcpy(manager->staging->nodes[record].name, leaf);
    result = vfs_state_validate(manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    result = vfs_storage_commit(manager, manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    VfsState *publish = manager->active;
    manager->active = manager->staging;
    manager->staging = publish;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_manager_initialize(
    VirtualFileSystemManager **manager, const char *image_base_path)
{
    VirtualFileSystemManager *created;
    if (manager == NULL || *manager != NULL || image_base_path == NULL
        || image_base_path[0] == '\0'
        || strlen(image_base_path) >= SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    created = (VirtualFileSystemManager *)calloc(1, sizeof(*created));
    if (created == NULL) {
        return VFS_RESULT_PERSISTENCE;
    }
    created->active = (VfsState *)calloc(1, sizeof(VfsState));
    created->staging = (VfsState *)calloc(1, sizeof(VfsState));
    created->verification = (VfsState *)calloc(1, sizeof(VfsState));
    if (created->active == NULL || created->staging == NULL
        || created->verification == NULL) {
        free(created->active);
        free(created->staging);
        free(created->verification);
        free(created);
        return VFS_RESULT_PERSISTENCE;
    }
    strcpy(created->image_base_path, image_base_path);
    created->current_directory = VFS_ROOT_RECORD_ID;
    {
        VfsResult result = vfs_storage_load(created);
        if (result != VFS_RESULT_OK) {
            free(created->active);
            free(created->staging);
            free(created->verification);
            free(created);
            return result;
        }
    }
    created->initialized = 1;
    *manager = created;
    return VFS_RESULT_OK;
}

void virtual_filesystem_manager_shutdown(VirtualFileSystemManager **manager)
{
    if (manager == NULL || *manager == NULL) {
        return;
    }
    (*manager)->initialized = 0;
    free((*manager)->verification);
    free((*manager)->staging);
    free((*manager)->active);
    free(*manager);
    *manager = NULL;
}

VfsResult virtual_filesystem_format(VirtualFileSystemManager *manager)
{
    VfsResult result;
    uint64_t timestamp;
    if (manager == NULL || !manager->initialized) {
        return VFS_RESULT_NOT_INITIALIZED;
    }
    timestamp = vfs_timestamp();
    if (timestamp == 0) {
        return VFS_RESULT_CLOCK_FAILURE;
    }
    memcpy(manager->staging, manager->active, sizeof(VfsState));
    vfs_state_initialize(manager->staging, timestamp);
    result = vfs_state_validate(manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    result = vfs_storage_commit(manager, manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    VfsState *publish = manager->active;
    manager->active = manager->staging;
    manager->staging = publish;
    manager->current_directory = VFS_ROOT_RECORD_ID;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_create_file(VirtualFileSystemManager *manager,
                                         const char *path)
{
    return create_object(manager, path, VFS_INTERNAL_FILE);
}

VfsResult virtual_filesystem_create_directory(
    VirtualFileSystemManager *manager, const char *path)
{
    return create_object(manager, path, VFS_INTERNAL_DIRECTORY);
}

VfsResult virtual_filesystem_delete_file(VirtualFileSystemManager *manager,
                                         const char *path)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || path == NULL || path[0] == '\0') {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    memcpy(manager->staging, manager->active, sizeof(VfsState));
    result = resolve_path(manager, manager->staging, path, &record,
                          NULL, NULL, 0);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (record == VFS_ROOT_RECORD_ID) {
        return VFS_RESULT_ROOT_OPERATION;
    }
    if (manager->staging->nodes[record].type != VFS_INTERNAL_FILE) {
        return VFS_RESULT_IS_DIRECTORY;
    }
    result = vfs_blocks_release(manager->staging,
                                manager->staging->nodes[record].first_block);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    memset(&manager->staging->nodes[record], 0, sizeof(VfsNode));
    manager->staging->nodes[record].first_block = VFS_NO_BLOCK;
    result = vfs_state_validate(manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    result = vfs_storage_commit(manager, manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    VfsState *publish = manager->active;
    manager->active = manager->staging;
    manager->staging = publish;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_read_file(const VirtualFileSystemManager *manager,
                                       const char *path,
                                       void *buffer,
                                       size_t buffer_capacity,
                                       size_t *bytes_read)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || path == NULL || bytes_read == NULL
        || (buffer_capacity > 0 && buffer == NULL)) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    *bytes_read = 0;
    result = resolve_path(manager, manager->active, path, &record,
                          NULL, NULL, 0);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (record == VFS_ROOT_RECORD_ID
        || manager->active->nodes[record].type != VFS_INTERNAL_FILE) {
        return VFS_RESULT_IS_DIRECTORY;
    }
    {
        uint64_t size = manager->active->nodes[record].size_bytes;
        if (size > SIZE_MAX) {
            *bytes_read = SIZE_MAX;
            return VFS_RESULT_BUFFER_TOO_SMALL;
        }
        *bytes_read = (size_t)size;
        if ((size_t)size > buffer_capacity) {
            return VFS_RESULT_BUFFER_TOO_SMALL;
        }
        if (size > 0) {
            result = vfs_blocks_read(manager->active,
                                     manager->active->nodes[record].first_block,
                                     size, 0, (uint8_t *)buffer,
                                     (size_t)size);
            if (result != VFS_RESULT_OK) {
                return result;
            }
        }
    }
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_write_file(VirtualFileSystemManager *manager,
                                        const char *path,
                                        const void *data,
                                        size_t data_size)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || path == NULL || (data_size > 0 && data == NULL)
        || data_size > SHADOW_VFS_CAPACITY_BYTES) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    memcpy(manager->staging, manager->active, sizeof(VfsState));
    result = resolve_path(manager, manager->staging, path, &record,
                          NULL, NULL, 0);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (record == VFS_ROOT_RECORD_ID
        || manager->staging->nodes[record].type != VFS_INTERNAL_FILE) {
        return VFS_RESULT_IS_DIRECTORY;
    }
    result = vfs_blocks_release(manager->staging,
                                manager->staging->nodes[record].first_block);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    manager->staging->nodes[record].first_block = VFS_NO_BLOCK;
    manager->staging->nodes[record].size_bytes = 0;
    if (data_size > 0) {
        result = vfs_blocks_write(manager->staging,
                                  &manager->staging->nodes[record].first_block,
                                  0, (const uint8_t *)data, data_size);
        if (result != VFS_RESULT_OK) {
            return result;
        }
    }
    manager->staging->nodes[record].size_bytes = (uint64_t)data_size;
    manager->staging->nodes[record].modified_at = vfs_timestamp();
    result = vfs_state_validate(manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    result = vfs_storage_commit(manager, manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    VfsState *publish = manager->active;
    manager->active = manager->staging;
    manager->staging = publish;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_append_file(VirtualFileSystemManager *manager,
                                         const char *path,
                                         const void *data,
                                         size_t data_size)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || path == NULL || (data_size > 0 && data == NULL)
        || data_size > SHADOW_VFS_CAPACITY_BYTES) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    memcpy(manager->staging, manager->active, sizeof(VfsState));
    result = resolve_path(manager, manager->staging, path, &record,
                          NULL, NULL, 0);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (record == VFS_ROOT_RECORD_ID
        || manager->staging->nodes[record].type != VFS_INTERNAL_FILE) {
        return VFS_RESULT_IS_DIRECTORY;
    }
    if (data_size == 0) {
        return vfs_storage_commit(manager, manager->staging);
    }
    result = vfs_blocks_append(
        manager->staging,
        &manager->staging->nodes[record].first_block,
        manager->staging->nodes[record].size_bytes,
        (const uint8_t *)data,
        data_size);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if ((uint64_t)data_size
        > UINT64_MAX - manager->staging->nodes[record].size_bytes) {
        return VFS_RESULT_STORAGE_FULL;
    }
    manager->staging->nodes[record].size_bytes += (uint64_t)data_size;
    manager->staging->nodes[record].modified_at = vfs_timestamp();
    result = vfs_state_validate(manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    result = vfs_storage_commit(manager, manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    VfsState *publish = manager->active;
    manager->active = manager->staging;
    manager->staging = publish;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_remove_directory(
    VirtualFileSystemManager *manager, const char *path)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || path == NULL || path[0] == '\0') {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    memcpy(manager->staging, manager->active, sizeof(VfsState));
    result = resolve_path(manager, manager->staging, path, &record,
                          NULL, NULL, 0);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (record == VFS_ROOT_RECORD_ID) {
        return VFS_RESULT_ROOT_OPERATION;
    }
    if (record == manager->current_directory) {
        return VFS_RESULT_CURRENT_DIRECTORY;
    }
    if (manager->staging->nodes[record].type != VFS_INTERNAL_DIRECTORY) {
        return VFS_RESULT_NOT_DIRECTORY;
    }
    for (uint16_t index = 0; index < SHADOW_VFS_RECORD_CAPACITY; index++) {
        if (manager->staging->nodes[index].used
            && manager->staging->nodes[index].parent_id == record) {
            return VFS_RESULT_DIRECTORY_NOT_EMPTY;
        }
    }
    {
        uint16_t ancestor = manager->current_directory;
        while (ancestor != VFS_ROOT_RECORD_ID) {
            if (ancestor == record) {
                return VFS_RESULT_CURRENT_DIRECTORY;
            }
            ancestor = manager->staging->nodes[ancestor].parent_id;
        }
    }
    memset(&manager->staging->nodes[record], 0, sizeof(VfsNode));
    manager->staging->nodes[record].first_block = VFS_NO_BLOCK;
    result = vfs_state_validate(manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    result = vfs_storage_commit(manager, manager->staging);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    VfsState *publish = manager->active;
    manager->active = manager->staging;
    manager->staging = publish;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_change_directory(
    VirtualFileSystemManager *manager, const char *path)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized) {
        return VFS_RESULT_NOT_INITIALIZED;
    }
    if (path == NULL || path[0] == '\0') {
        record = VFS_ROOT_RECORD_ID;
    } else {
        result = resolve_path(manager, manager->active, path, &record,
                              NULL, NULL, 0);
        if (result != VFS_RESULT_OK) {
            return result;
        }
    }
    if (!manager->active->nodes[record].used
        || manager->active->nodes[record].type != VFS_INTERNAL_DIRECTORY) {
        return VFS_RESULT_NOT_DIRECTORY;
    }
    manager->current_directory = record;
    return VFS_RESULT_OK;
}

static VfsResult build_directory_path(const VfsState *state,
                                      uint16_t record,
                                      char *buffer,
                                      size_t capacity,
                                      size_t *required)
{
    char parts[VFS_IMAGE_HEADER_SIZE + SHADOW_VFS_DIRECTORY_DEPTH_MAX]
              [SHADOW_VFS_NAME_MAX + 1U];
    size_t count = 0;
    size_t offset = 0;
    uint16_t current = record;

    if (buffer == NULL || required == NULL || capacity == 0) {
        if (required != NULL) {
            *required = 1;
        }
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    while (current != VFS_ROOT_RECORD_ID) {
        if (count >= SHADOW_VFS_DIRECTORY_DEPTH_MAX
            || !state->nodes[current].used) {
            return VFS_RESULT_CORRUPT;
        }
        strcpy(parts[count++], state->nodes[current].name);
        current = state->nodes[current].parent_id;
    }
    for (size_t index = count; index > 0; index--) {
        size_t name_length = strlen(parts[index - 1]);
        if (offset + 1U + name_length >= SHADOW_VFS_PATH_MAX + 1U) {
            return VFS_RESULT_PATH_TOO_LONG;
        }
        buffer[offset++] = '/';
        memcpy(&buffer[offset], parts[index - 1], name_length);
        offset += name_length;
    }
    if (offset == 0) {
        buffer[offset++] = '/';
    }
    buffer[offset] = '\0';
    *required = offset + 1U;
    if (capacity < *required) {
        return VFS_RESULT_BUFFER_TOO_SMALL;
    }
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_get_working_directory(
    const VirtualFileSystemManager *manager,
    char *buffer,
    size_t buffer_capacity,
    size_t *required_capacity)
{
    if (manager == NULL || !manager->initialized
        || buffer == NULL || required_capacity == NULL) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    return build_directory_path(manager->active, manager->current_directory,
                                buffer, buffer_capacity, required_capacity);
}

VfsResult virtual_filesystem_get_metadata(
    const VirtualFileSystemManager *manager,
    const char *path,
    VfsMetadata *metadata)
{
    uint16_t record;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || path == NULL || metadata == NULL) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    result = resolve_path(manager, manager->active, path, &record,
                          NULL, NULL, 0);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    memset(metadata, 0, sizeof(*metadata));
    metadata->record_id = record;
    metadata->type = manager->active->nodes[record].type
                         == VFS_INTERNAL_FILE
                     ? VFS_OBJECT_FILE
                     : VFS_OBJECT_DIRECTORY;
    metadata->parent_record_id =
        manager->active->nodes[record].parent_id;
    strcpy(metadata->name, manager->active->nodes[record].name);
    if (record == VFS_ROOT_RECORD_ID) {
        strcpy(metadata->name, "/");
    }
    metadata->size_bytes = manager->active->nodes[record].size_bytes;
    {
        uint16_t block = manager->active->nodes[record].first_block;
        uint64_t blocks = 0;
        while (block != VFS_NO_BLOCK) {
            if (++blocks > SHADOW_VFS_BLOCK_COUNT) {
                return VFS_RESULT_CORRUPT;
            }
            block = manager->active->next_block[block];
        }
        metadata->allocated_blocks = blocks;
    }
    metadata->created_at =
        manager->active->nodes[record].created_at;
    metadata->modified_at =
        manager->active->nodes[record].modified_at;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_list_directory(
    const VirtualFileSystemManager *manager,
    const char *path,
    char *buffer,
    size_t buffer_capacity,
    size_t *required_capacity)
{
    uint16_t record;
    VfsResult result;
    size_t offset = 0;
    size_t output_size = 0;
    size_t entry_count = 0;

    if (manager == NULL || !manager->initialized
        || required_capacity == NULL
        || (buffer == NULL && buffer_capacity != 0)) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    *required_capacity = 0;
    if (path == NULL || path[0] == '\0') {
        record = manager->current_directory;
    } else {
        result = resolve_path(manager, manager->active, path, &record,
                              NULL, NULL, 0);
        if (result != VFS_RESULT_OK) {
            return result;
        }
    }
    if (manager->active->nodes[record].type != VFS_INTERNAL_DIRECTORY) {
        return VFS_RESULT_NOT_DIRECTORY;
    }
    for (uint16_t index = 0; index < SHADOW_VFS_RECORD_CAPACITY; index++) {
        const VfsNode *node = &manager->active->nodes[index];
        size_t name_length;
        size_t separator_size;
        if (!node->used || node->parent_id != record) {
            continue;
        }
        name_length = strlen(node->name);
        separator_size = entry_count == 0 ? 0U : 1U;
        if (name_length > SIZE_MAX - output_size
            || separator_size > SIZE_MAX - output_size - name_length) {
            return VFS_RESULT_PATH_TOO_LONG;
        }
        output_size += separator_size + name_length;
        entry_count++;
    }
    if (output_size == SIZE_MAX) {
        return VFS_RESULT_PATH_TOO_LONG;
    }
    *required_capacity = output_size + 1U;
    if (buffer_capacity < *required_capacity) {
        return VFS_RESULT_BUFFER_TOO_SMALL;
    }
    if (buffer == NULL) {
        return VFS_RESULT_BUFFER_TOO_SMALL;
    }
    for (uint16_t index = 0; index < SHADOW_VFS_RECORD_CAPACITY; index++) {
        const VfsNode *node = &manager->active->nodes[index];
        size_t name_length;
        if (!node->used || node->parent_id != record) {
            continue;
        }
        name_length = strlen(node->name);
        if (offset > 0) {
            buffer[offset++] = '\n';
        }
        memcpy(&buffer[offset], node->name, name_length);
        offset += name_length;
    }
    buffer[offset] = '\0';
    return VFS_RESULT_OK;
}

static VfsResult append_tree_text(char *buffer,
                                  size_t buffer_capacity,
                                  size_t *offset,
                                  const char *text)
{
    size_t length = strlen(text);
    if (*offset > SIZE_MAX - length - 1U) {
        return VFS_RESULT_PATH_TOO_LONG;
    }
    if (*offset + length + 1U > buffer_capacity) {
        return VFS_RESULT_BUFFER_TOO_SMALL;
    }
    memcpy(&buffer[*offset], text, length);
    *offset += length;
    buffer[*offset] = '\0';
    return VFS_RESULT_OK;
}

static VfsResult append_tree_node(const VfsState *state,
                                  uint16_t record,
                                  unsigned depth,
                                  char *buffer,
                                  size_t buffer_capacity,
                                  size_t *offset)
{
    VfsResult result;
    char line[96];
    if (depth > SHADOW_VFS_DIRECTORY_DEPTH_MAX
        || record >= SHADOW_VFS_RECORD_CAPACITY
        || !state->nodes[record].used) {
        return VFS_RESULT_CORRUPT;
    }
    (void)snprintf(line, sizeof(line), "%*s%s%s\n",
                   (int)(depth * 2U),
                   "",
                   state->nodes[record].name,
                   state->nodes[record].type == VFS_INTERNAL_DIRECTORY
                       ? "/"
                       : "");
    result = append_tree_text(buffer, buffer_capacity, offset, line);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (state->nodes[record].type == VFS_INTERNAL_DIRECTORY) {
        for (uint16_t child = 0; child < SHADOW_VFS_RECORD_CAPACITY;
             child++) {
            if (child != VFS_ROOT_RECORD_ID
                && state->nodes[child].used
                && state->nodes[child].parent_id == record) {
                result = append_tree_node(state, child, depth + 1U,
                                          buffer, buffer_capacity, offset);
                if (result != VFS_RESULT_OK) {
                    return result;
                }
            }
        }
    }
    return VFS_RESULT_OK;
}

static VfsResult measure_tree_node(const VfsState *state,
                                   uint16_t record,
                                   unsigned depth,
                                   size_t *output_size)
{
    const VfsNode *node;
    size_t line_size;

    if (depth > SHADOW_VFS_DIRECTORY_DEPTH_MAX
        || record >= SHADOW_VFS_RECORD_CAPACITY
        || !state->nodes[record].used || output_size == NULL) {
        return VFS_RESULT_CORRUPT;
    }
    node = &state->nodes[record];
    line_size = (size_t)depth * 2U + strlen(node->name)
        + (node->type == VFS_INTERNAL_DIRECTORY ? 1U : 0U) + 1U;
    if (line_size > SIZE_MAX - *output_size) {
        return VFS_RESULT_PATH_TOO_LONG;
    }
    *output_size += line_size;
    if (node->type == VFS_INTERNAL_DIRECTORY) {
        for (uint16_t child = 0; child < SHADOW_VFS_RECORD_CAPACITY;
             child++) {
            if (child != VFS_ROOT_RECORD_ID
                && state->nodes[child].used
                && state->nodes[child].parent_id == record) {
                VfsResult result =
                    measure_tree_node(state, child, depth + 1U, output_size);
                if (result != VFS_RESULT_OK) {
                    return result;
                }
            }
        }
    }
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_tree(
    const VirtualFileSystemManager *manager,
    const char *path,
    char *buffer,
    size_t buffer_capacity,
    size_t *required_capacity)
{
    uint16_t record;
    size_t offset = 0;
    size_t output_size = 0;
    VfsResult result;
    if (manager == NULL || !manager->initialized
        || required_capacity == NULL
        || (buffer == NULL && buffer_capacity != 0)) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    *required_capacity = 0;
    if (path == NULL || path[0] == '\0') {
        record = manager->current_directory;
    } else {
        result = resolve_path(manager, manager->active, path, &record,
                              NULL, NULL, 0);
        if (result != VFS_RESULT_OK) {
            return result;
        }
    }
    if (manager->active->nodes[record].type != VFS_INTERNAL_DIRECTORY) {
        return VFS_RESULT_NOT_DIRECTORY;
    }
    result = measure_tree_node(manager->active, record, 0, &output_size);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (output_size == SIZE_MAX) {
        return VFS_RESULT_PATH_TOO_LONG;
    }
    *required_capacity = output_size + 1U;
    if (buffer_capacity < *required_capacity) {
        return VFS_RESULT_BUFFER_TOO_SMALL;
    }
    if (buffer == NULL) {
        return VFS_RESULT_BUFFER_TOO_SMALL;
    }
    buffer[0] = '\0';
    result = append_tree_node(manager->active, record, 0,
                              buffer, buffer_capacity, &offset);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_get_statistics(
    const VirtualFileSystemManager *manager,
    VfsStatistics *statistics)
{
    uint64_t used_blocks = 0;
    uint64_t files = 0;
    uint64_t directories = 0;
    if (manager == NULL || !manager->initialized || statistics == NULL) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    for (uint16_t block = 0; block < SHADOW_VFS_BLOCK_COUNT; block++) {
        if (vfs_block_is_allocated(manager->active, block)) {
            used_blocks++;
        }
    }
    for (uint16_t record = 0; record < SHADOW_VFS_RECORD_CAPACITY;
         record++) {
        if (!manager->active->nodes[record].used) {
            continue;
        }
        if (manager->active->nodes[record].type == VFS_INTERNAL_FILE) {
            files++;
        } else if (manager->active->nodes[record].type
                   == VFS_INTERNAL_DIRECTORY
                   && record != VFS_ROOT_RECORD_ID) {
            directories++;
        }
    }
    memset(statistics, 0, sizeof(*statistics));
    statistics->total_capacity_bytes = SHADOW_VFS_CAPACITY_BYTES;
    statistics->used_capacity_bytes =
        used_blocks * SHADOW_VFS_BLOCK_SIZE_BYTES;
    statistics->free_capacity_bytes =
        SHADOW_VFS_CAPACITY_BYTES - statistics->used_capacity_bytes;
    statistics->used_blocks = used_blocks;
    statistics->free_blocks = SHADOW_VFS_BLOCK_COUNT - used_blocks;
    statistics->total_files = files;
    statistics->total_directories = directories;
    return VFS_RESULT_OK;
}

VfsResult virtual_filesystem_check_integrity(
    const VirtualFileSystemManager *manager)
{
    if (manager == NULL || !manager->initialized) {
        return VFS_RESULT_NOT_INITIALIZED;
    }
    return vfs_state_validate(manager->active);
}

const char *virtual_filesystem_result_name(VfsResult result)
{
    switch (result) {
    case VFS_RESULT_OK: return "operation succeeded";
    case VFS_RESULT_INVALID_ARGUMENT: return "invalid argument";
    case VFS_RESULT_NOT_INITIALIZED: return "VFS is not initialized";
    case VFS_RESULT_ALREADY_EXISTS: return "a file or directory already exists";
    case VFS_RESULT_NOT_FOUND: return "path was not found";
    case VFS_RESULT_NOT_DIRECTORY: return "path is not a directory";
    case VFS_RESULT_IS_DIRECTORY: return "path is a directory";
    case VFS_RESULT_DIRECTORY_NOT_EMPTY: return "directory is not empty";
    case VFS_RESULT_ROOT_OPERATION: return "root directory cannot be modified";
    case VFS_RESULT_CURRENT_DIRECTORY: return "current directory cannot be removed";
    case VFS_RESULT_INVALID_NAME: return "invalid name";
    case VFS_RESULT_INVALID_PATH: return "invalid path";
    case VFS_RESULT_NAME_TOO_LONG: return "name exceeds 31 bytes";
    case VFS_RESULT_PATH_TOO_LONG: return "path exceeds 255 bytes";
    case VFS_RESULT_DEPTH_LIMIT: return "maximum directory depth exceeded";
    case VFS_RESULT_METADATA_FULL: return "metadata table is full";
    case VFS_RESULT_STORAGE_FULL: return "simulated storage is full";
    case VFS_RESULT_BUFFER_TOO_SMALL: return "output buffer is too small";
    case VFS_RESULT_PERMISSION_DENIED: return "host storage permission denied";
    case VFS_RESULT_PERSISTENCE: return "persistent image update failed";
    case VFS_RESULT_IMAGE_CORRUPT: return "storage image is corrupted";
    case VFS_RESULT_IMAGE_INCOMPATIBLE: return "storage image format is incompatible";
    case VFS_RESULT_IMAGE_AMBIGUOUS: return "equal-generation storage images are ambiguous";
    case VFS_RESULT_GENERATION_EXHAUSTED: return "storage generation exhausted";
    case VFS_RESULT_CLOCK_FAILURE: return "system clock is unavailable";
    case VFS_RESULT_CORRUPT: return "VFS integrity check failed";
    default: return "unknown VFS error";
    }
}

const char *virtual_filesystem_object_type_name(VfsObjectType type)
{
    return type == VFS_OBJECT_FILE ? "FILE"
                                   : type == VFS_OBJECT_DIRECTORY
                                         ? "DIRECTORY"
                                         : "UNKNOWN";
}

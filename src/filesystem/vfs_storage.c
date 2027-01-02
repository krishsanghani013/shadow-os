#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include <errno.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

#include "vfs_internal.h"
#include "logger.h"

static const uint8_t VFS_MAGIC[4] = {'S', 'V', 'F', 'S'};

static void put_u32le(uint8_t *buffer, uint32_t value)
{
    buffer[0] = (uint8_t)value;
    buffer[1] = (uint8_t)(value >> 8);
    buffer[2] = (uint8_t)(value >> 16);
    buffer[3] = (uint8_t)(value >> 24);
}

static void put_u64le(uint8_t *buffer, uint64_t value)
{
    for (unsigned index = 0; index < 8; index++) {
        buffer[index] = (uint8_t)(value >> (index * 8U));
    }
}

static uint32_t get_u32le(const uint8_t *buffer)
{
    return (uint32_t)buffer[0]
        | ((uint32_t)buffer[1] << 8)
        | ((uint32_t)buffer[2] << 16)
        | ((uint32_t)buffer[3] << 24);
}

static uint64_t get_u64le(const uint8_t *buffer)
{
    uint64_t value = 0;
    for (unsigned index = 0; index < 8; index++) {
        value |= (uint64_t)buffer[index] << (index * 8U);
    }
    return value;
}

static uint32_t crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = UINT32_MAX;
    for (size_t index = 0; index < size; index++) {
        crc ^= data[index];
        for (unsigned bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (uint32_t)(-(int32_t)(crc & 1U)
                                           & UINT32_C(0xEDB88320));
        }
    }
    return ~crc;
}

static void slot_path(const VirtualFileSystemManager *manager,
                      int slot,
                      char *path,
                      size_t capacity)
{
    if (slot == 0) {
        (void)snprintf(path, capacity, "%s.a", manager->image_base_path);
    } else {
        (void)snprintf(path, capacity, "%s.b", manager->image_base_path);
    }
}

static VfsResult serialize_state(const VfsState *state,
                                 uint8_t *payload,
                                 size_t payload_capacity)
{
    size_t offset = 0;
    if (state == NULL || payload == NULL
        || payload_capacity < VFS_SERIALIZED_PAYLOAD_SIZE) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    memset(payload, 0, payload_capacity);
    for (uint16_t record = 0; record < SHADOW_VFS_RECORD_CAPACITY;
         record++) {
        const VfsNode *node = &state->nodes[record];
        uint8_t *field = &payload[offset];
        put_u32le(field, node->used);
        put_u32le(field + 4, node->type);
        put_u32le(field + 8, node->parent_id);
        put_u32le(field + 12, node->first_block);
        put_u32le(field + 16, node->size_bytes);
        put_u32le(field + 20, node->size_bytes >> 32);
        put_u64le(field + 24, node->created_at);
        put_u64le(field + 32, node->modified_at);
        memcpy(field + 40, node->name, sizeof(node->name));
        offset += VFS_SERIALIZED_RECORD_SIZE;
    }
    memcpy(&payload[offset], state->block_bitmap, sizeof(state->block_bitmap));
    offset += sizeof(state->block_bitmap);
    for (uint16_t block = 0; block < SHADOW_VFS_BLOCK_COUNT; block++) {
        put_u32le(&payload[offset], state->next_block[block]);
        offset += VFS_SERIALIZED_BLOCK_LINK_SIZE;
    }
    memcpy(&payload[offset], state->data, sizeof(state->data));
    offset += sizeof(state->data);
    if (offset != VFS_SERIALIZED_PAYLOAD_SIZE) {
        return VFS_RESULT_CORRUPT;
    }
    return VFS_RESULT_OK;
}

static VfsResult deserialize_state(const uint8_t *payload,
                                   size_t payload_size,
                                   VfsState *state)
{
    size_t offset = 0;
    if (payload == NULL || state == NULL
        || payload_size != VFS_SERIALIZED_PAYLOAD_SIZE) {
        return VFS_RESULT_IMAGE_CORRUPT;
    }
    memset(state, 0, sizeof(*state));
    for (uint16_t record = 0; record < SHADOW_VFS_RECORD_CAPACITY;
         record++) {
        const uint8_t *field = &payload[offset];
        VfsNode *node = &state->nodes[record];
        uint32_t used = get_u32le(field);
        uint32_t type = get_u32le(field + 4);
        uint32_t parent = get_u32le(field + 8);
        uint32_t first = get_u32le(field + 12);
        uint64_t size = get_u32le(field + 16);
        size |= (uint64_t)get_u32le(field + 20) << 32;

        if (used > 1U || type > UINT8_MAX || parent > UINT16_MAX
            || first > UINT16_MAX) {
            return VFS_RESULT_IMAGE_CORRUPT;
        }
        node->used = (uint8_t)used;
        node->type = (uint8_t)type;
        node->parent_id = (uint16_t)parent;
        node->first_block = (uint16_t)first;
        node->size_bytes = size;
        node->created_at = get_u64le(field + 24);
        node->modified_at = get_u64le(field + 32);
        memcpy(node->name, field + 40, sizeof(node->name));
        offset += VFS_SERIALIZED_RECORD_SIZE;
    }
    memcpy(state->block_bitmap, &payload[offset], sizeof(state->block_bitmap));
    offset += sizeof(state->block_bitmap);
    for (uint16_t block = 0; block < SHADOW_VFS_BLOCK_COUNT; block++) {
        uint32_t next = get_u32le(&payload[offset]);
        if (next != (uint32_t)VFS_NO_BLOCK
            && next >= SHADOW_VFS_BLOCK_COUNT) {
            return VFS_RESULT_IMAGE_CORRUPT;
        }
        state->next_block[block] =
            next == (uint32_t)VFS_NO_BLOCK
                ? VFS_NO_BLOCK
                : (uint16_t)next;
        offset += VFS_SERIALIZED_BLOCK_LINK_SIZE;
    }
    memcpy(state->data, &payload[offset], sizeof(state->data));
    offset += sizeof(state->data);
    if (offset != payload_size) {
        return VFS_RESULT_IMAGE_CORRUPT;
    }
    return vfs_state_validate(state);
}

typedef enum {
    SLOT_ABSENT = 0,
    SLOT_VALID,
    SLOT_CORRUPT,
    SLOT_UNSUPPORTED
} SlotStatus;

typedef struct {
    SlotStatus status;
    uint64_t generation;
    VfsState state;
} SlotImage;

static VfsResult read_slot(const char *path,
                           SlotImage *slot)
{
    FILE *file;
    uint8_t header[VFS_IMAGE_HEADER_SIZE];
    uint8_t *payload = NULL;
    size_t payload_length;
    size_t read_count;
    uint32_t stored_checksum;
    uint32_t computed_checksum;
    uint32_t version;
    VfsResult result;

    slot->status = SLOT_ABSENT;
    slot->generation = 0;
    memset(&slot->state, 0, sizeof(slot->state));
    errno = 0;
    file = fopen(path, "rb");
    if (file == NULL) {
#ifdef _WIN32
        if (errno == EACCES || errno == EPERM) {
            return VFS_RESULT_PERMISSION_DENIED;
        }
        if (errno == ENOENT) {
            DWORD attributes = GetFileAttributesA(path);
            if (attributes == INVALID_FILE_ATTRIBUTES) {
                DWORD error = GetLastError();
                if (error == ERROR_FILE_NOT_FOUND
                    || error == ERROR_PATH_NOT_FOUND) {
                    return VFS_RESULT_OK;
                }
                if (error == ERROR_ACCESS_DENIED) {
                    return VFS_RESULT_PERMISSION_DENIED;
                }
            }
        }
        return VFS_RESULT_PERSISTENCE;
#else
        if (errno == ENOENT) {
            return VFS_RESULT_OK;
        }
        if (errno == EACCES || errno == EPERM) {
            return VFS_RESULT_PERMISSION_DENIED;
        }
        return VFS_RESULT_PERSISTENCE;
#endif
    }
    read_count = fread(header, 1, sizeof(header), file);
    if (read_count != sizeof(header)
        || memcmp(header, VFS_MAGIC, sizeof(VFS_MAGIC)) != 0) {
        fclose(file);
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    version = get_u32le(header + 4);
    slot->generation = get_u64le(header + 8);
    if (version != VFS_IMAGE_FORMAT_VERSION) {
        fclose(file);
        slot->status = SLOT_UNSUPPORTED;
        return VFS_RESULT_OK;
    }
    if (get_u32le(header + 16) != SHADOW_VFS_BLOCK_COUNT
        || get_u32le(header + 20) != SHADOW_VFS_RECORD_CAPACITY) {
        fclose(file);
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    payload_length = (size_t)get_u64le(header + 24);
    stored_checksum = get_u32le(header + 32);
    if (payload_length != VFS_SERIALIZED_PAYLOAD_SIZE
        || fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    {
        long file_size = ftell(file);
        if (file_size < 0
            || (uint64_t)file_size
                   != (uint64_t)VFS_IMAGE_HEADER_SIZE + payload_length) {
            fclose(file);
            slot->status = SLOT_CORRUPT;
            return VFS_RESULT_OK;
        }
    }
    rewind(file);
    read_count = fread(header, 1, sizeof(header), file);
    if (read_count != sizeof(header)) {
        fclose(file);
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    payload = (uint8_t *)malloc(payload_length);
    if (payload == NULL) {
        fclose(file);
        return VFS_RESULT_PERSISTENCE;
    }
    read_count = fread(payload, 1, payload_length, file);
    if (fclose(file) != 0 || read_count != payload_length) {
        free(payload);
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    computed_checksum = crc32(payload, payload_length);
    if (computed_checksum != stored_checksum) {
        free(payload);
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    result = deserialize_state(payload, payload_length, &slot->state);
    free(payload);
    if (result != VFS_RESULT_OK) {
        slot->status = SLOT_CORRUPT;
        return VFS_RESULT_OK;
    }
    slot->status = SLOT_VALID;
    return VFS_RESULT_OK;
}

VfsResult vfs_storage_load(VirtualFileSystemManager *manager)
{
    char a_path[SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY + 2U];
    char b_path[SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY + 2U];
    SlotImage *a;
    SlotImage *b;
    VfsResult result;

    a = (SlotImage *)calloc(1, sizeof(*a));
    b = (SlotImage *)calloc(1, sizeof(*b));
    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        return VFS_RESULT_PERSISTENCE;
    }
    slot_path(manager, 0, a_path, sizeof(a_path));
    slot_path(manager, 1, b_path, sizeof(b_path));
    result = read_slot(a_path, a);
    if (result != VFS_RESULT_OK) {
        free(a);
        free(b);
        return result;
    }
    result = read_slot(b_path, b);
    if (result != VFS_RESULT_OK) {
        free(a);
        free(b);
        return result;
    }

    if (a->status == SLOT_UNSUPPORTED || b->status == SLOT_UNSUPPORTED) {
        SlotImage *unsupported =
            a->status == SLOT_UNSUPPORTED ? a : b;
        SlotImage *valid =
            a->status == SLOT_VALID ? a
                                    : b->status == SLOT_VALID ? b : NULL;
        if (valid == NULL || unsupported->generation >= valid->generation) {
            free(a);
            free(b);
            return VFS_RESULT_IMAGE_INCOMPATIBLE;
        }
        memcpy(manager->active, &valid->state, sizeof(VfsState));
        manager->generation = valid->generation;
        manager->active_slot = valid == a ? 0 : 1;
        logger_write(LOG_LEVEL_WARNING,
                     "VFS ignored older unsupported image generation");
        free(a);
        free(b);
        return VFS_RESULT_OK;
    }

    if (a->status == SLOT_VALID && b->status == SLOT_VALID) {
        if (a->generation == b->generation) {
            if (vfs_state_equal(&a->state, &b->state)) {
                memcpy(manager->active, &a->state, sizeof(VfsState));
                manager->generation = a->generation;
                manager->active_slot = 0;
                free(a);
                free(b);
                return VFS_RESULT_OK;
            }
            free(a);
            free(b);
            return VFS_RESULT_IMAGE_AMBIGUOUS;
        }
        if (a->generation > b->generation) {
            memcpy(manager->active, &a->state, sizeof(VfsState));
            manager->generation = a->generation;
            manager->active_slot = 0;
        } else {
            memcpy(manager->active, &b->state, sizeof(VfsState));
            manager->generation = b->generation;
            manager->active_slot = 1;
        }
        free(a);
        free(b);
        return VFS_RESULT_OK;
    }
    if (a->status == SLOT_VALID) {
        memcpy(manager->active, &a->state, sizeof(VfsState));
        manager->generation = a->generation;
        manager->active_slot = 0;
        if (b->status == SLOT_CORRUPT) {
            logger_write(LOG_LEVEL_WARNING,
                         "VFS loaded valid slot A and ignored damaged slot B");
        }
        free(a);
        free(b);
        return VFS_RESULT_OK;
    }
    if (b->status == SLOT_VALID) {
        memcpy(manager->active, &b->state, sizeof(VfsState));
        manager->generation = b->generation;
        manager->active_slot = 1;
        if (a->status == SLOT_CORRUPT) {
            logger_write(LOG_LEVEL_WARNING,
                         "VFS loaded valid slot B and ignored damaged slot A");
        }
        free(a);
        free(b);
        return VFS_RESULT_OK;
    }
    if (a->status == SLOT_ABSENT && b->status == SLOT_ABSENT) {
        uint64_t timestamp = (uint64_t)time(NULL);
        vfs_state_initialize(manager->active, timestamp);
        manager->generation = 0;
        manager->active_slot = -1;
        result = vfs_state_validate(manager->active);
        if (result != VFS_RESULT_OK) {
            free(a);
            free(b);
            return result;
        }
        result = vfs_storage_commit(manager, manager->active);
        free(a);
        free(b);
        return result;
    }
    if (a->status == SLOT_CORRUPT || b->status == SLOT_CORRUPT) {
        if (a->status == SLOT_UNSUPPORTED || b->status == SLOT_UNSUPPORTED) {
            free(a);
            free(b);
            return VFS_RESULT_IMAGE_INCOMPATIBLE;
        }
        free(a);
        free(b);
        return VFS_RESULT_IMAGE_CORRUPT;
    }
    free(a);
    free(b);
    return VFS_RESULT_IMAGE_CORRUPT;
}

VfsResult vfs_storage_commit(VirtualFileSystemManager *manager,
                             const VfsState *state)
{
    char target_path[SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY + 2U];
    char temp_path[SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY + 24U];
    uint8_t header[VFS_IMAGE_HEADER_SIZE];
    uint8_t *payload;
    FILE *file;
    uint32_t checksum;
    int target_slot;
    uint64_t new_generation;
#ifndef _WIN32
    char directory[SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY];
    size_t directory_length;
    size_t path_length;
    int separator_index = -1;
    int directory_fd;
#endif

    if (manager == NULL || state == NULL) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    if (manager->generation == UINT64_MAX) {
        return VFS_RESULT_GENERATION_EXHAUSTED;
    }
    new_generation = manager->generation + UINT64_C(1);
    payload = (uint8_t *)malloc(VFS_SERIALIZED_PAYLOAD_SIZE);
    if (payload == NULL) {
        return VFS_RESULT_PERSISTENCE;
    }
    if (serialize_state(state, payload, VFS_SERIALIZED_PAYLOAD_SIZE)
        != VFS_RESULT_OK) {
        free(payload);
        return VFS_RESULT_PERSISTENCE;
    }
    checksum = crc32(payload, VFS_SERIALIZED_PAYLOAD_SIZE);
    memset(header, 0, sizeof(header));
    memcpy(header, VFS_MAGIC, sizeof(VFS_MAGIC));
    put_u32le(header + 4, VFS_IMAGE_FORMAT_VERSION);
    put_u64le(header + 8, new_generation);
    put_u32le(header + 16, SHADOW_VFS_BLOCK_COUNT);
    put_u32le(header + 20, SHADOW_VFS_RECORD_CAPACITY);
    put_u64le(header + 24, VFS_SERIALIZED_PAYLOAD_SIZE);
    put_u32le(header + 32, checksum);
    put_u32le(header + 36, VFS_IMAGE_FORMAT_VERSION);

    target_slot = manager->active_slot == 0 ? 1 : 0;
    if (manager->active_slot < 0) {
        target_slot = 0;
    }
    slot_path(manager, target_slot, target_path, sizeof(target_path));
    (void)snprintf(temp_path, sizeof(temp_path), "%s.tmp", target_path);
    remove(temp_path);
    file = fopen(temp_path, "wb");
    if (file == NULL) {
        free(payload);
        return VFS_RESULT_PERMISSION_DENIED;
    }
    if (fwrite(header, 1, sizeof(header), file) != sizeof(header)
        || fwrite(payload, 1, VFS_SERIALIZED_PAYLOAD_SIZE, file)
               != VFS_SERIALIZED_PAYLOAD_SIZE
        || fflush(file) != 0) {
        fclose(file);
        remove(temp_path);
        free(payload);
        return VFS_RESULT_PERSISTENCE;
    }
#ifdef _WIN32
    {
        HANDLE temp_handle = CreateFileA(
            temp_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        BOOL flush_succeeded = temp_handle != INVALID_HANDLE_VALUE
            && FlushFileBuffers(temp_handle);
        BOOL close_succeeded = temp_handle == INVALID_HANDLE_VALUE
            || CloseHandle(temp_handle);
        if (!flush_succeeded || !close_succeeded) {
            fclose(file);
            remove(temp_path);
            free(payload);
            return VFS_RESULT_PERSISTENCE;
        }
    }
    if (fclose(file) != 0) {
        remove(temp_path);
        free(payload);
        return VFS_RESULT_PERSISTENCE;
    }
    if (!MoveFileExA(temp_path, target_path,
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove(temp_path);
        free(payload);
        return VFS_RESULT_PERSISTENCE;
    }
#else
    {
        int flush_failed = fsync(fileno(file)) != 0;
        int close_failed = fclose(file) != 0;
        if (flush_failed || close_failed) {
            remove(temp_path);
            free(payload);
            return VFS_RESULT_PERSISTENCE;
        }
    }
    path_length = strlen(manager->image_base_path);
    for (size_t index = 0; index < path_length; index++) {
        if (manager->image_base_path[index] == '/'
            || manager->image_base_path[index] == '\\') {
            separator_index = (int)index;
        }
    }
    if (separator_index < 0) {
        strcpy(directory, ".");
    } else {
        directory_length = (size_t)separator_index;
        if (directory_length == 0) {
            directory_length = 1;
        }
        if (directory_length >= sizeof(directory)) {
            remove(temp_path);
            free(payload);
            return VFS_RESULT_PERSISTENCE;
        }
        memcpy(directory, manager->image_base_path, directory_length);
        directory[directory_length] = '\0';
    }
    directory_fd = open(directory, O_RDONLY);
    if (directory_fd < 0) {
        remove(temp_path);
        free(payload);
        return errno == EACCES ? VFS_RESULT_PERMISSION_DENIED
                               : VFS_RESULT_PERSISTENCE;
    }
    if (rename(temp_path, target_path) != 0) {
        int saved_errno = errno;
        close(directory_fd);
        remove(temp_path);
        free(payload);
        return saved_errno == EACCES ? VFS_RESULT_PERMISSION_DENIED
                                     : VFS_RESULT_PERSISTENCE;
    }
    if (fsync(directory_fd) != 0) {
        int saved_errno = errno;
        (void)remove(target_path);
        (void)fsync(directory_fd);
        close(directory_fd);
        free(payload);
        return saved_errno == EACCES ? VFS_RESULT_PERMISSION_DENIED
                                     : VFS_RESULT_PERSISTENCE;
    }
    if (close(directory_fd) != 0) {
        (void)remove(target_path);
        free(payload);
        return VFS_RESULT_PERSISTENCE;
    }
#endif
    free(payload);
    manager->generation = new_generation;
    manager->active_slot = target_slot;
    return VFS_RESULT_OK;
}

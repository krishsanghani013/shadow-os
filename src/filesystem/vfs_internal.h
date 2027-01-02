#ifndef SHADOW_VFS_INTERNAL_H
#define SHADOW_VFS_INTERNAL_H

#include <stdint.h>

#include "virtual_filesystem.h"

#define VFS_NO_BLOCK UINT16_MAX
#define VFS_ROOT_RECORD_ID 0U
#define VFS_BITMAP_SIZE (SHADOW_VFS_BLOCK_COUNT / 8U)
#define VFS_IMAGE_FORMAT_VERSION 2U
#define VFS_IMAGE_HEADER_SIZE 48U
#define VFS_SERIALIZED_RECORD_FIELDS_SIZE 40U
#define VFS_SERIALIZED_RECORD_SIZE \
    (VFS_SERIALIZED_RECORD_FIELDS_SIZE + SHADOW_VFS_NAME_MAX + 1U)
#define VFS_SERIALIZED_BLOCK_LINK_SIZE 4U
#define VFS_SERIALIZED_PAYLOAD_SIZE \
    (SHADOW_VFS_RECORD_CAPACITY * VFS_SERIALIZED_RECORD_SIZE \
     + VFS_BITMAP_SIZE \
     + SHADOW_VFS_BLOCK_COUNT * VFS_SERIALIZED_BLOCK_LINK_SIZE \
     + SHADOW_VFS_CAPACITY_BYTES)

_Static_assert(VFS_SERIALIZED_RECORD_SIZE == 72U,
               "serialized VFS record must be 72 bytes");
_Static_assert(VFS_SERIALIZED_PAYLOAD_SIZE
                   == SHADOW_VFS_RECORD_CAPACITY * 72U + VFS_BITMAP_SIZE
                          + SHADOW_VFS_BLOCK_COUNT * 4U
                          + SHADOW_VFS_CAPACITY_BYTES,
               "serialized VFS payload size is inconsistent");

typedef enum {
    VFS_INTERNAL_FILE = 1,
    VFS_INTERNAL_DIRECTORY = 2
} VfsInternalObjectType;

typedef struct {
    uint8_t used;
    uint8_t type;
    uint16_t parent_id;
    uint16_t first_block;
    uint16_t reserved;
    uint64_t size_bytes;
    uint64_t created_at;
    uint64_t modified_at;
    char name[SHADOW_VFS_NAME_MAX + 1U];
} VfsNode;

typedef struct VfsState {
    VfsNode nodes[SHADOW_VFS_RECORD_CAPACITY];
    uint8_t block_bitmap[VFS_BITMAP_SIZE];
    uint16_t next_block[SHADOW_VFS_BLOCK_COUNT];
    uint8_t data[SHADOW_VFS_BLOCK_COUNT][SHADOW_VFS_BLOCK_SIZE_BYTES];
} VfsState;

struct VirtualFileSystemManager {
    uint32_t initialized;
    VfsState *active;
    VfsState *staging;
    VfsState *verification;
    char image_base_path[SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY];
    uint64_t generation;
    int active_slot;
    uint16_t current_directory;
};

void vfs_state_initialize(VfsState *state, uint64_t timestamp);
VfsResult vfs_state_validate(const VfsState *state);
int vfs_state_equal(const VfsState *left, const VfsState *right);
int vfs_block_is_allocated(const VfsState *state, uint16_t block);
void vfs_block_set_allocated(VfsState *state, uint16_t block, int allocated);
VfsResult vfs_blocks_write(VfsState *state,
                           uint16_t *first_block,
                           uint64_t offset,
                           const uint8_t *data,
                           size_t data_size);
VfsResult vfs_blocks_append(VfsState *state,
                            uint16_t *first_block,
                            uint64_t original_size,
                            const uint8_t *data,
                            size_t data_size);
VfsResult vfs_blocks_release(VfsState *state, uint16_t first_block);
VfsResult vfs_blocks_read(const VfsState *state,
                          uint16_t first_block,
                          uint64_t file_size,
                          uint64_t offset,
                          uint8_t *buffer,
                          size_t data_size);

VfsResult vfs_storage_load(VirtualFileSystemManager *manager);
VfsResult vfs_storage_commit(VirtualFileSystemManager *manager,
                             const VfsState *state);

#endif

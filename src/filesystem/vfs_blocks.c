#include <string.h>

#include "vfs_internal.h"

static int bit_is_set(const uint8_t *bitmap, uint16_t block)
{
    return (bitmap[block / 8U] & (uint8_t)(1U << (block % 8U))) != 0;
}

int vfs_block_is_allocated(const VfsState *state, uint16_t block)
{
    if (state == NULL || block >= SHADOW_VFS_BLOCK_COUNT) {
        return 0;
    }
    return bit_is_set(state->block_bitmap, block);
}

void vfs_block_set_allocated(VfsState *state, uint16_t block, int allocated)
{
    uint8_t mask;

    if (state == NULL || block >= SHADOW_VFS_BLOCK_COUNT) {
        return;
    }
    mask = (uint8_t)(1U << (block % 8U));
    if (allocated) {
        state->block_bitmap[block / 8U] |= mask;
    } else {
        state->block_bitmap[block / 8U] &= (uint8_t)~mask;
    }
}

static VfsResult inspect_chain(const VfsState *state,
                               uint16_t first_block,
                               uint16_t *last_block,
                               size_t *block_count)
{
    uint8_t visited[VFS_BITMAP_SIZE] = {0};
    uint16_t current = first_block;
    uint16_t previous = VFS_NO_BLOCK;
    size_t count = 0;

    while (current != VFS_NO_BLOCK) {
        uint8_t mask;
        if (current >= SHADOW_VFS_BLOCK_COUNT
            || !vfs_block_is_allocated(state, current)) {
            return VFS_RESULT_CORRUPT;
        }
        mask = (uint8_t)(1U << (current % 8U));
        if ((visited[current / 8U] & mask) != 0
            || count >= SHADOW_VFS_BLOCK_COUNT) {
            return VFS_RESULT_CORRUPT;
        }
        visited[current / 8U] |= mask;
        previous = current;
        current = state->next_block[current];
        count++;
    }
    if (last_block != NULL) {
        *last_block = previous;
    }
    if (block_count != NULL) {
        *block_count = count;
    }
    return VFS_RESULT_OK;
}

static VfsResult allocate_block(VfsState *state,
                                uint16_t *last_block,
                                uint16_t *allocated)
{
    uint16_t block;

    for (block = 0; block < SHADOW_VFS_BLOCK_COUNT; block++) {
        if (!vfs_block_is_allocated(state, block)) {
            vfs_block_set_allocated(state, block, 1);
            state->next_block[block] = VFS_NO_BLOCK;
            memset(state->data[block], 0, SHADOW_VFS_BLOCK_SIZE_BYTES);
            if (*last_block != VFS_NO_BLOCK) {
                state->next_block[*last_block] = block;
            }
            *last_block = block;
            *allocated = block;
            return VFS_RESULT_OK;
        }
    }
    return VFS_RESULT_STORAGE_FULL;
}

static VfsResult ensure_capacity(VfsState *state,
                                 uint16_t *first_block,
                                 size_t required_blocks)
{
    uint16_t last_block;
    size_t existing_blocks;
    VfsResult result =
        inspect_chain(state, *first_block, &last_block, &existing_blocks);

    if (result != VFS_RESULT_OK) {
        return result;
    }
    if (required_blocks > SHADOW_VFS_BLOCK_COUNT) {
        return VFS_RESULT_STORAGE_FULL;
    }
    while (existing_blocks < required_blocks) {
        uint16_t allocated;
        result = allocate_block(state, &last_block, &allocated);
        if (result != VFS_RESULT_OK) {
            return result;
        }
        if (*first_block == VFS_NO_BLOCK) {
            *first_block = allocated;
        }
        existing_blocks++;
    }
    if (existing_blocks > required_blocks) {
        return VFS_RESULT_CORRUPT;
    }
    return VFS_RESULT_OK;
}

static VfsResult copy_into_chain(VfsState *state,
                                 uint16_t first_block,
                                 uint64_t offset,
                                 const uint8_t *data,
                                 size_t data_size)
{
    uint64_t cursor = offset;
    size_t copied = 0;
    uint16_t current = first_block;
    uint64_t skip_blocks =
        offset / (uint64_t)SHADOW_VFS_BLOCK_SIZE_BYTES;

    while (skip_blocks > 0 && current != VFS_NO_BLOCK) {
        current = state->next_block[current];
        skip_blocks--;
    }
    if (data_size > 0 && current == VFS_NO_BLOCK) {
        return VFS_RESULT_CORRUPT;
    }
    while (copied < data_size) {
        size_t in_block =
            (size_t)(cursor % (uint64_t)SHADOW_VFS_BLOCK_SIZE_BYTES);
        size_t available = SHADOW_VFS_BLOCK_SIZE_BYTES - in_block;
        size_t remaining = data_size - copied;
        size_t amount = remaining < available ? remaining : available;

        if (current == VFS_NO_BLOCK
            || !vfs_block_is_allocated(state, current)) {
            return VFS_RESULT_CORRUPT;
        }
        memcpy(&state->data[current][in_block], &data[copied], amount);
        copied += amount;
        cursor += amount;
        if (copied < data_size) {
            current = state->next_block[current];
        }
    }
    return VFS_RESULT_OK;
}

VfsResult vfs_blocks_write(VfsState *state,
                           uint16_t *first_block,
                           uint64_t offset,
                           const uint8_t *data,
                           size_t data_size)
{
    uint64_t end;
    uint64_t blocks_required_64;
    size_t required_blocks;
    VfsResult result;

    if (state == NULL || first_block == NULL
        || (data_size > 0 && data == NULL)
        || UINT64_MAX - offset < (uint64_t)data_size) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    end = offset + (uint64_t)data_size;
    if (end > SHADOW_VFS_CAPACITY_BYTES) {
        return VFS_RESULT_STORAGE_FULL;
    }
    if (end == 0) {
        return VFS_RESULT_OK;
    }
    blocks_required_64 =
        (end + SHADOW_VFS_BLOCK_SIZE_BYTES - 1U)
        / SHADOW_VFS_BLOCK_SIZE_BYTES;
    if (blocks_required_64 > SHADOW_VFS_BLOCK_COUNT) {
        return VFS_RESULT_STORAGE_FULL;
    }
    required_blocks = (size_t)blocks_required_64;
    result = ensure_capacity(state, first_block, required_blocks);
    if (result != VFS_RESULT_OK) {
        return result;
    }
    return copy_into_chain(state, *first_block, offset, data, data_size);
}

VfsResult vfs_blocks_append(VfsState *state,
                            uint16_t *first_block,
                            uint64_t original_size,
                            const uint8_t *data,
                            size_t data_size)
{
    uint64_t end;
    uint64_t expected_blocks;
    size_t actual_blocks;
    VfsResult result;

    if (state == NULL || first_block == NULL
        || (data_size > 0 && data == NULL)
        || UINT64_MAX - original_size < (uint64_t)data_size) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    end = original_size + (uint64_t)data_size;
    if (end > SHADOW_VFS_CAPACITY_BYTES) {
        return VFS_RESULT_STORAGE_FULL;
    }
    expected_blocks =
        (original_size + SHADOW_VFS_BLOCK_SIZE_BYTES - 1U)
        / SHADOW_VFS_BLOCK_SIZE_BYTES;
    result = inspect_chain(state, *first_block, NULL, &actual_blocks);
    if (result != VFS_RESULT_OK || actual_blocks != expected_blocks) {
        return VFS_RESULT_CORRUPT;
    }
    return vfs_blocks_write(state, first_block, original_size, data,
                            data_size);
}

VfsResult vfs_blocks_release(VfsState *state, uint16_t first_block)
{
    uint8_t visited[VFS_BITMAP_SIZE] = {0};
    uint16_t current = first_block;
    size_t count = 0;

    while (current != VFS_NO_BLOCK) {
        uint16_t next;
        uint8_t mask;

        if (current >= SHADOW_VFS_BLOCK_COUNT
            || !vfs_block_is_allocated(state, current)
            || count >= SHADOW_VFS_BLOCK_COUNT) {
            return VFS_RESULT_CORRUPT;
        }
        mask = (uint8_t)(1U << (current % 8U));
        if ((visited[current / 8U] & mask) != 0) {
            return VFS_RESULT_CORRUPT;
        }
        visited[current / 8U] |= mask;
        next = state->next_block[current];
        vfs_block_set_allocated(state, current, 0);
        state->next_block[current] = VFS_NO_BLOCK;
        memset(state->data[current], 0, SHADOW_VFS_BLOCK_SIZE_BYTES);
        current = next;
        count++;
    }
    return VFS_RESULT_OK;
}

VfsResult vfs_blocks_read(const VfsState *state,
                          uint16_t first_block,
                          uint64_t file_size,
                          uint64_t offset,
                          uint8_t *buffer,
                          size_t data_size)
{
    uint64_t end;
    uint64_t expected_blocks;
    size_t actual_blocks;
    size_t copied = 0;
    uint64_t cursor = offset;
    uint64_t skip_blocks;
    uint16_t current = first_block;
    VfsResult result;

    if (state == NULL || (data_size > 0 && buffer == NULL)
        || UINT64_MAX - offset < (uint64_t)data_size) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    end = offset + (uint64_t)data_size;
    if (end > file_size) {
        return VFS_RESULT_INVALID_ARGUMENT;
    }
    expected_blocks =
        (file_size + SHADOW_VFS_BLOCK_SIZE_BYTES - 1U)
        / SHADOW_VFS_BLOCK_SIZE_BYTES;
    result = inspect_chain(state, first_block, NULL, &actual_blocks);
    if (result != VFS_RESULT_OK || actual_blocks != expected_blocks) {
        return VFS_RESULT_CORRUPT;
    }
    if (data_size == 0) {
        return VFS_RESULT_OK;
    }
    skip_blocks = offset / SHADOW_VFS_BLOCK_SIZE_BYTES;
    while (skip_blocks > 0) {
        if (current == VFS_NO_BLOCK) {
            return VFS_RESULT_CORRUPT;
        }
        current = state->next_block[current];
        skip_blocks--;
    }
    while (copied < data_size) {
        size_t in_block =
            (size_t)(cursor % (uint64_t)SHADOW_VFS_BLOCK_SIZE_BYTES);
        size_t available = SHADOW_VFS_BLOCK_SIZE_BYTES - in_block;
        size_t remaining = data_size - copied;
        size_t amount = remaining < available ? remaining : available;

        if (current == VFS_NO_BLOCK
            || !vfs_block_is_allocated(state, current)) {
            return VFS_RESULT_CORRUPT;
        }
        memcpy(&buffer[copied], &state->data[current][in_block], amount);
        copied += amount;
        cursor += amount;
        if (copied < data_size) {
            current = state->next_block[current];
        }
    }
    return VFS_RESULT_OK;
}

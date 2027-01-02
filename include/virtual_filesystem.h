#ifndef SHADOW_VIRTUAL_FILESYSTEM_H
#define SHADOW_VIRTUAL_FILESYSTEM_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"

#define SHADOW_VFS_BLOCK_SIZE_BYTES 4096U
#define SHADOW_VFS_BLOCK_COUNT 256U
#define SHADOW_VFS_CAPACITY_BYTES \
    ((uint64_t)SHADOW_VFS_BLOCK_SIZE_BYTES * SHADOW_VFS_BLOCK_COUNT)
#define SHADOW_VFS_RECORD_CAPACITY 256U
#define SHADOW_VFS_NAME_MAX 31U
#define SHADOW_VFS_PATH_MAX 255U
#define SHADOW_VFS_DIRECTORY_DEPTH_MAX 16U
#define SHADOW_VFS_IMAGE_BASE_PATH_CAPACITY 512U

typedef struct VirtualFileSystemManager VirtualFileSystemManager;

typedef enum {
    VFS_RESULT_OK = 0,
    VFS_RESULT_INVALID_ARGUMENT,
    VFS_RESULT_NOT_INITIALIZED,
    VFS_RESULT_ALREADY_EXISTS,
    VFS_RESULT_NOT_FOUND,
    VFS_RESULT_NOT_DIRECTORY,
    VFS_RESULT_IS_DIRECTORY,
    VFS_RESULT_DIRECTORY_NOT_EMPTY,
    VFS_RESULT_ROOT_OPERATION,
    VFS_RESULT_CURRENT_DIRECTORY,
    VFS_RESULT_INVALID_NAME,
    VFS_RESULT_INVALID_PATH,
    VFS_RESULT_NAME_TOO_LONG,
    VFS_RESULT_PATH_TOO_LONG,
    VFS_RESULT_DEPTH_LIMIT,
    VFS_RESULT_METADATA_FULL,
    VFS_RESULT_STORAGE_FULL,
    VFS_RESULT_BUFFER_TOO_SMALL,
    VFS_RESULT_PERMISSION_DENIED,
    VFS_RESULT_PERSISTENCE,
    VFS_RESULT_IMAGE_CORRUPT,
    VFS_RESULT_IMAGE_INCOMPATIBLE,
    VFS_RESULT_IMAGE_AMBIGUOUS,
    VFS_RESULT_GENERATION_EXHAUSTED,
    VFS_RESULT_CLOCK_FAILURE,
    VFS_RESULT_CORRUPT
} VfsResult;

typedef enum {
    VFS_OBJECT_FILE = 1,
    VFS_OBJECT_DIRECTORY = 2
} VfsObjectType;

typedef struct {
    uint16_t record_id;
    VfsObjectType type;
    uint16_t parent_record_id;
    char name[SHADOW_VFS_NAME_MAX + 1U];
    uint64_t size_bytes;
    uint64_t allocated_blocks;
    uint64_t created_at;
    uint64_t modified_at;
} VfsMetadata;

typedef struct {
    uint64_t total_capacity_bytes;
    uint64_t used_capacity_bytes;
    uint64_t free_capacity_bytes;
    uint64_t used_blocks;
    uint64_t free_blocks;
    uint64_t total_files;
    uint64_t total_directories;
} VfsStatistics;

/*
 * On success, *manager owns its internal state and must be released with
 * virtual_filesystem_manager_shutdown. The image base path is copied.
 */
VfsResult virtual_filesystem_manager_initialize(
    VirtualFileSystemManager **manager,
    const char *image_base_path);
void virtual_filesystem_manager_shutdown(
    VirtualFileSystemManager **manager);

/* Explicit destructive format; shell callers must confirm first. */
VfsResult virtual_filesystem_format(VirtualFileSystemManager *manager);

VfsResult virtual_filesystem_create_file(VirtualFileSystemManager *manager,
                                         const char *path);
/*
 * Reads binary bytes without adding a terminator. On success, bytes_read is
 * the number of bytes copied. On BUFFER_TOO_SMALL, it is the required byte
 * capacity; a NULL buffer with zero capacity may be used to query the size.
 */
VfsResult virtual_filesystem_read_file(const VirtualFileSystemManager *manager,
                                       const char *path,
                                       void *buffer,
                                       size_t buffer_capacity,
                                       size_t *bytes_read);
VfsResult virtual_filesystem_write_file(VirtualFileSystemManager *manager,
                                        const char *path,
                                        const void *data,
                                        size_t data_size);
VfsResult virtual_filesystem_append_file(VirtualFileSystemManager *manager,
                                         const char *path,
                                         const void *data,
                                         size_t data_size);
VfsResult virtual_filesystem_delete_file(VirtualFileSystemManager *manager,
                                         const char *path);

VfsResult virtual_filesystem_create_directory(
    VirtualFileSystemManager *manager, const char *path);
VfsResult virtual_filesystem_remove_directory(
    VirtualFileSystemManager *manager, const char *path);
VfsResult virtual_filesystem_change_directory(
    VirtualFileSystemManager *manager, const char *path);
VfsResult virtual_filesystem_get_working_directory(
    const VirtualFileSystemManager *manager,
    char *buffer,
    size_t buffer_capacity,
    size_t *required_capacity);

VfsResult virtual_filesystem_get_metadata(
    const VirtualFileSystemManager *manager,
    const char *path,
    VfsMetadata *metadata);
/*
 * Listing/tree output is newline-separated text, NUL-terminated, and caller
 * owned. required_capacity includes the terminator on success and
 * BUFFER_TOO_SMALL; NULL/zero-capacity queries return the exact requirement.
 */
VfsResult virtual_filesystem_list_directory(
    const VirtualFileSystemManager *manager,
    const char *path,
    char *buffer,
    size_t buffer_capacity,
    size_t *required_capacity);
VfsResult virtual_filesystem_tree(
    const VirtualFileSystemManager *manager,
    const char *path,
    char *buffer,
    size_t buffer_capacity,
    size_t *required_capacity);
VfsResult virtual_filesystem_get_statistics(
    const VirtualFileSystemManager *manager,
    VfsStatistics *statistics);
VfsResult virtual_filesystem_check_integrity(
    const VirtualFileSystemManager *manager);

const char *virtual_filesystem_result_name(VfsResult result);
const char *virtual_filesystem_object_type_name(VfsObjectType type);

#endif

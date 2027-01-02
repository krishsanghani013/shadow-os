#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define CREATE_TEST_DIRECTORY(path) _mkdir(path)
#else
#include <sys/stat.h>
#include <unistd.h>
#define CREATE_TEST_DIRECTORY(path) mkdir(path, 0700)
#endif

#include "virtual_filesystem.h"
#include "vfs_internal.h"

static int check_int(const char *label, int actual, int expected)
{
    if (actual != expected) {
        fprintf(stderr, "FAIL: %s: got %d, expected %d\n",
                label, actual, expected);
        return 0;
    }
    return 1;
}

static const char *test_base = "vfs-test";
static const char *test_image = "vfs-test/shadow.vfs";

static void remove_test_files(void)
{
    remove("vfs-test/shadow.vfs.a");
    remove("vfs-test/shadow.vfs.b");
    remove("vfs-test/shadow.vfs.tmp");
}

static void remove_test_directory(const char *path)
{
#ifdef _WIN32
    _rmdir(path);
#else
    rmdir(path);
#endif
}

static void write_u32le(uint8_t *buffer, uint32_t value)
{
    buffer[0] = (uint8_t)value;
    buffer[1] = (uint8_t)(value >> 8);
    buffer[2] = (uint8_t)(value >> 16);
    buffer[3] = (uint8_t)(value >> 24);
}

static int write_header_u64(const char *path, long offset, uint64_t value)
{
    uint8_t bytes[8];
    FILE *file;
    for (unsigned index = 0; index < 8; index++) {
        bytes[index] = (uint8_t)(value >> (index * 8U));
    }
    file = fopen(path, "r+b");
    if (file == NULL || fseek(file, offset, SEEK_SET) != 0) {
        if (file != NULL) {
            fclose(file);
        }
        return 0;
    }
    if (fwrite(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
        fclose(file);
        return 0;
    }
    return fclose(file) == 0;
}

static uint32_t test_crc32(const uint8_t *data, size_t size)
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

static int read_generation(const char *path, uint64_t *generation)
{
    FILE *file = fopen(path, "rb");
    uint8_t bytes[8];
    if (file == NULL || fseek(file, 8, SEEK_SET) != 0
        || fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
        if (file != NULL) {
            fclose(file);
        }
        return 0;
    }
    fclose(file);
    *generation = 0;
    for (unsigned index = 0; index < 8; index++) {
        *generation |= (uint64_t)bytes[index] << (index * 8U);
    }
    return 1;
}

static int read_image_size(const char *path, long *image_size)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL || fseek(file, 0, SEEK_END) != 0) {
        if (file != NULL) {
            fclose(file);
        }
        return 0;
    }
    *image_size = ftell(file);
    fclose(file);
    return *image_size >= 0;
}

static int corrupt_parent_fields(const char *path,
                                 uint32_t first_parent,
                                 uint32_t second_parent,
                                 int modify_second)
{
    FILE *file = fopen(path, "rb");
    uint8_t *image;
    long length;
    size_t payload_length = VFS_SERIALIZED_PAYLOAD_SIZE;
    int okay = 0;

    if (file == NULL || fseek(file, 0, SEEK_END) != 0
        || (length = ftell(file)) < 0
        || (size_t)length != VFS_IMAGE_HEADER_SIZE + payload_length
        || fseek(file, 0, SEEK_SET) != 0) {
        if (file != NULL) {
            fclose(file);
        }
        return 0;
    }
    image = (uint8_t *)malloc((size_t)length);
    if (image == NULL) {
        fclose(file);
        return 0;
    }
    if (fread(image, 1, (size_t)length, file) != (size_t)length) {
        fclose(file);
        free(image);
        return 0;
    }
    fclose(file);

    write_u32le(&image[VFS_IMAGE_HEADER_SIZE
                       + VFS_SERIALIZED_RECORD_SIZE + 8U],
                first_parent);
    if (modify_second) {
        write_u32le(&image[VFS_IMAGE_HEADER_SIZE
                           + 2U * VFS_SERIALIZED_RECORD_SIZE + 8U],
                    second_parent);
    }
    write_u32le(&image[32],
                test_crc32(&image[VFS_IMAGE_HEADER_SIZE], payload_length));
    file = fopen(path, "wb");
    if (file != NULL) {
        int write_ok = fwrite(image, 1, (size_t)length, file)
            == (size_t)length;
        int close_ok = fclose(file) == 0;
        okay = write_ok && close_ok;
    }
    free(image);
    return okay;
}

static int corrupt_both_slots(uint32_t parent_a, uint32_t parent_b,
                              int modify_second)
{
    return corrupt_parent_fields("vfs-test/shadow.vfs.a", parent_a,
                                 parent_b, modify_second)
        && corrupt_parent_fields("vfs-test/shadow.vfs.b", parent_a,
                                 parent_b, modify_second);
}

static int test_basic_operations(void)
{
    VirtualFileSystemManager *vfs = NULL;
    uint8_t binary[] = {0, 1, 2, 127, 255};
    uint8_t read_buffer[64];
    size_t bytes_read = 0;
    VfsStatistics statistics;
    VfsMetadata metadata;
    char cwd[256];
    size_t required;
    int passed = 1;

    remove_test_files();
    CREATE_TEST_DIRECTORY(test_base);
    passed &= check_int("initialize", virtual_filesystem_manager_initialize(
                            &vfs, test_image), VFS_RESULT_OK);
    passed &= check_int("create file", virtual_filesystem_create_file(
                            vfs, "/input.bin"), VFS_RESULT_OK);
    passed &= check_int("write binary", virtual_filesystem_write_file(
                            vfs, "/input.bin", binary, sizeof(binary)),
                        VFS_RESULT_OK);
    passed &= check_int("read binary", virtual_filesystem_read_file(
                            vfs, "/input.bin", read_buffer,
                            sizeof(read_buffer), &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("binary size", (int)bytes_read,
                        (int)sizeof(binary));
    passed &= check_int("binary contents",
                        memcmp(read_buffer, binary, sizeof(binary)), 0);
    passed &= check_int("append", virtual_filesystem_append_file(
                            vfs, "/input.bin", "xy", 2), VFS_RESULT_OK);
    passed &= check_int("read append", virtual_filesystem_read_file(
                            vfs, "/input.bin", read_buffer,
                            sizeof(read_buffer), &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("append size", (int)bytes_read,
                        (int)sizeof(binary) + 2);
    passed &= check_int("append contents",
                        memcmp(&read_buffer[sizeof(binary)], "xy", 2), 0);
    passed &= check_int("overwrite", virtual_filesystem_write_file(
                            vfs, "/input.bin", "new", 3), VFS_RESULT_OK);
    passed &= check_int("read overwrite", virtual_filesystem_read_file(
                            vfs, "/input.bin", read_buffer,
                            sizeof(read_buffer), &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("overwrite size", (int)bytes_read, 3);
    passed &= check_int("metadata", virtual_filesystem_get_metadata(
                            vfs, "/input.bin", &metadata), VFS_RESULT_OK);
    passed &= check_int("metadata size", (int)metadata.size_bytes, 3);

    passed &= check_int("mkdir nested", virtual_filesystem_create_directory(
                            vfs, "/docs"), VFS_RESULT_OK);
    passed &= check_int("mkdir child", virtual_filesystem_create_directory(
                            vfs, "/docs/sub"), VFS_RESULT_OK);
    passed &= check_int("cd docs", virtual_filesystem_change_directory(
                            vfs, "/docs"), VFS_RESULT_OK);
    passed &= check_int("pwd", virtual_filesystem_get_working_directory(
                            vfs, cwd, sizeof(cwd), &required),
                        VFS_RESULT_OK);
    passed &= check_int("pwd text", strcmp(cwd, "/docs"), 0);
    passed &= check_int("relative create",
                        virtual_filesystem_create_file(vfs, "note.txt"),
                        VFS_RESULT_OK);
    passed &= check_int("dot cd", virtual_filesystem_change_directory(
                            vfs, "./sub"), VFS_RESULT_OK);
    passed &= check_int("dotdot cd", virtual_filesystem_change_directory(
                            vfs, ".."), VFS_RESULT_OK);
    passed &= check_int("cd root", virtual_filesystem_change_directory(
                            vfs, "/"), VFS_RESULT_OK);
    passed &= check_int("remove nonempty", virtual_filesystem_remove_directory(
                            vfs, "/docs"), VFS_RESULT_DIRECTORY_NOT_EMPTY);
    passed &= check_int("root delete", virtual_filesystem_delete_file(
                            vfs, "/"), VFS_RESULT_ROOT_OPERATION);
    passed &= check_int("integrity", virtual_filesystem_check_integrity(vfs),
                        VFS_RESULT_OK);
    passed &= check_int("statistics", virtual_filesystem_get_statistics(
                            vfs, &statistics), VFS_RESULT_OK);
    passed &= check_int("used blocks", statistics.used_blocks > 0, 1);
    virtual_filesystem_manager_shutdown(&vfs);
    return passed;
}

static int test_output_sizes_and_trailing_separators(void)
{
    VirtualFileSystemManager *vfs = NULL;
    uint8_t data[] = {0x10, 0x00, 0xFE, 0x7F, 0xA5};
    uint8_t read_exact[sizeof(data)];
    uint8_t read_small[sizeof(data) - 1U];
    char list_small[5];
    char list_exact[6];
    char empty_list[1];
    char tree_small[2];
    char *tree_exact = NULL;
    size_t bytes_read = 0;
    size_t required = 0;
    int passed = 1;

    remove_test_files();
    CREATE_TEST_DIRECTORY(test_base);
    passed &= check_int("output-size initialize",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("listing directory",
                        virtual_filesystem_create_directory(vfs, "/listing"),
                        VFS_RESULT_OK);
    passed &= check_int("listing abc",
                        virtual_filesystem_create_file(vfs, "/listing/abc"),
                        VFS_RESULT_OK);
    passed &= check_int("listing x",
                        virtual_filesystem_create_file(vfs, "/listing/x"),
                        VFS_RESULT_OK);
    passed &= check_int("empty directory",
                        virtual_filesystem_create_directory(vfs, "/emptydir"),
                        VFS_RESULT_OK);
    passed &= check_int("payload file",
                        virtual_filesystem_create_file(vfs, "/payload"),
                        VFS_RESULT_OK);
    passed &= check_int("payload write",
                        virtual_filesystem_write_file(vfs, "/payload", data,
                                                      sizeof(data)),
                        VFS_RESULT_OK);
    passed &= check_int("empty file",
                        virtual_filesystem_create_file(vfs, "/emptyfile"),
                        VFS_RESULT_OK);

    memset(read_small, 0xCC, sizeof(read_small));
    passed &= check_int("binary undersized read",
                        virtual_filesystem_read_file(vfs, "/payload",
                                                     read_small,
                                                     sizeof(read_small),
                                                     &bytes_read),
                        VFS_RESULT_BUFFER_TOO_SMALL);
    passed &= check_int("binary required bytes", (int)bytes_read,
                        (int)sizeof(data));
    passed &= check_int("binary undersized unchanged",
                        read_small[0] == 0xCC
                            && read_small[sizeof(read_small) - 1U] == 0xCC,
                        1);
    passed &= check_int("binary exact read",
                        virtual_filesystem_read_file(vfs, "/payload",
                                                     read_exact,
                                                     sizeof(read_exact),
                                                     &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("binary exact byte count", (int)bytes_read,
                        (int)sizeof(data));
    passed &= check_int("binary exact contents",
                        memcmp(read_exact, data, sizeof(data)), 0);
    passed &= check_int("empty binary query",
                        virtual_filesystem_read_file(vfs, "/emptyfile", NULL,
                                                     0, &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("empty binary size", (int)bytes_read, 0);

    memset(list_small, 'Q', sizeof(list_small));
    passed &= check_int("listing size query",
                        virtual_filesystem_list_directory(vfs, "/listing",
                                                          NULL, 0, &required),
                        VFS_RESULT_BUFFER_TOO_SMALL);
    passed &= check_int("listing exact requirement", (int)required, 6);
    passed &= check_int("listing undersized",
                        virtual_filesystem_list_directory(vfs, "/listing",
                                                          list_small,
                                                          sizeof(list_small),
                                                          &required),
                        VFS_RESULT_BUFFER_TOO_SMALL);
    passed &= check_int("listing undersized requirement", (int)required, 6);
    passed &= check_int("listing undersized unchanged",
                        memcmp(list_small, "QQQQQ", sizeof(list_small)), 0);
    passed &= check_int("listing exact",
                        virtual_filesystem_list_directory(vfs, "/listing",
                                                          list_exact,
                                                          sizeof(list_exact),
                                                          &required),
                        VFS_RESULT_OK);
    passed &= check_int("listing exact text", strcmp(list_exact, "abc\nx"), 0);
    passed &= check_int("listing exact capacity", (int)required, 6);
    passed &= check_int("empty listing query",
                        virtual_filesystem_list_directory(vfs, "/emptydir",
                                                          NULL, 0, &required),
                        VFS_RESULT_BUFFER_TOO_SMALL);
    passed &= check_int("empty listing requirement", (int)required, 1);
    passed &= check_int("empty listing output",
                        virtual_filesystem_list_directory(vfs, "/emptydir",
                                                          empty_list,
                                                          sizeof(empty_list),
                                                          &required),
                        VFS_RESULT_OK);
    passed &= check_int("empty listing is terminated",
                        empty_list[0] == '\0' && required == 1, 1);

    memset(tree_small, 'T', sizeof(tree_small));
    passed &= check_int("tree size query",
                        virtual_filesystem_tree(vfs, "/",
                                                NULL, 0, &required),
                        VFS_RESULT_BUFFER_TOO_SMALL);
    passed &= check_int("tree has exact requirement", required > 1, 1);
    passed &= check_int("tree undersized",
                        virtual_filesystem_tree(vfs, "/", tree_small,
                                                sizeof(tree_small), &required),
                        VFS_RESULT_BUFFER_TOO_SMALL);
    passed &= check_int("tree undersized unchanged",
                        memcmp(tree_small, "TT", sizeof(tree_small)), 0);
    tree_exact = (char *)malloc(required);
    if (tree_exact == NULL) {
        fputs("FAIL: unable to allocate exact tree output buffer\n", stderr);
        passed = 0;
    } else {
        passed &= check_int("tree exact",
                            virtual_filesystem_tree(vfs, "/", tree_exact,
                                                    required, &required),
                            VFS_RESULT_OK);
        passed &= check_int("tree exact required capacity",
                            (int)required, (int)(strlen(tree_exact) + 1U));
        free(tree_exact);
    }

    passed &= check_int("new file trailing separator",
                        virtual_filesystem_create_file(vfs, "/missing/"),
                        VFS_RESULT_NOT_DIRECTORY);
    passed &= check_int("existing file trailing separator",
                        virtual_filesystem_create_file(vfs, "/payload/"),
                        VFS_RESULT_NOT_DIRECTORY);
    passed &= check_int("directory trailing separator",
                        virtual_filesystem_create_directory(vfs,
                                                            "/trailing-dir/"),
                        VFS_RESULT_OK);
    passed &= check_int("navigate trailing directory",
                        virtual_filesystem_change_directory(vfs,
                                                            "/trailing-dir/"),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    return passed;
}

static int test_persistence(void)
{
    VirtualFileSystemManager *vfs = NULL;
    uint8_t buffer[64];
    size_t bytes_read = 0;
    int passed = 1;

    passed &= check_int("reopen", virtual_filesystem_manager_initialize(
                            &vfs, test_image), VFS_RESULT_OK);
    passed &= check_int("read persisted", virtual_filesystem_read_file(
                            vfs, "/input.bin", buffer, sizeof(buffer),
                            &bytes_read), VFS_RESULT_OK);
    passed &= check_int("persisted size", (int)bytes_read, 3);
    passed &= check_int("persisted contents", memcmp(buffer, "new", 3), 0);
    passed &= check_int("persistence integrity",
                        virtual_filesystem_check_integrity(vfs),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    return passed;
}

static int test_long_name_and_generation_across_restarts(void)
{
    const char *long_name = "/1234567890123456789012345678901";
    VirtualFileSystemManager *vfs = NULL;
    uint8_t buffer[32];
    size_t bytes_read = 0;
    uint64_t generation_a = 0;
    uint64_t generation_b = 0;
    uint64_t previous_generation = 0;
    uint64_t newest_generation = 0;
    long image_size = 0;
    int passed = 1;

    passed &= check_int("generation test format", 
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("generation test clear",
                        virtual_filesystem_format(vfs), VFS_RESULT_OK);
    passed &= check_int("31-character filename",
                        virtual_filesystem_create_file(vfs, long_name),
                        VFS_RESULT_OK);
    passed &= check_int("31-character write",
                        virtual_filesystem_write_file(vfs, long_name,
                                                      "one", 3),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);

    passed &= check_int("long name reopen 1",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("long name append",
                        virtual_filesystem_append_file(vfs, long_name,
                                                       " two", 4),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);

    passed &= check_int("long name reopen 2",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("additional mutation",
                        virtual_filesystem_create_directory(vfs, "/more"),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);

    passed &= check_int("long name reopen 3",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("long name persisted",
                        virtual_filesystem_read_file(vfs, long_name,
                                                     buffer, sizeof(buffer),
                                                     &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("long name bytes", (int)bytes_read, 7);
    passed &= check_int("long name contents", memcmp(buffer, "one two", 7), 0);
    passed &= check_int("payload/image size",
                        read_image_size("vfs-test/shadow.vfs.a", &image_size)
                            ? (int)image_size : -1,
                        1068112);
    virtual_filesystem_manager_shutdown(&vfs);

    if (!read_generation("vfs-test/shadow.vfs.a", &generation_a)
        || !read_generation("vfs-test/shadow.vfs.b", &generation_b)) {
        fputs("FAIL: unable to inspect persisted generation headers\n", stderr);
        passed = 0;
    } else {
        newest_generation =
            generation_a > generation_b ? generation_a : generation_b;
        previous_generation =
            generation_a < generation_b ? generation_a : generation_b;
        passed &= check_int("generations strictly distinct",
                            newest_generation > previous_generation, 1);
    }
    return passed;
}

static int test_failed_commit_preserves_state(void)
{
    VirtualFileSystemManager *vfs = NULL;
    uint8_t buffer[32];
    size_t bytes_read = 0;
    int passed = 1;

    remove_test_files();
    CREATE_TEST_DIRECTORY(test_base);
    passed &= check_int("failed persistence initialize",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("failed persistence create",
                        virtual_filesystem_create_file(vfs, "/stable"),
                        VFS_RESULT_OK);
    passed &= check_int("failed persistence write",
                        virtual_filesystem_write_file(vfs, "/stable",
                                                      "preserve", 8),
                        VFS_RESULT_OK);
    remove("vfs-test/shadow.vfs.b");
    CREATE_TEST_DIRECTORY("vfs-test/shadow.vfs.b");
    passed &= check_int("persistence failure",
                        virtual_filesystem_append_file(vfs, "/stable",
                                                       " lost", 5),
                        VFS_RESULT_PERSISTENCE);
    passed &= check_int("active state preserved",
                        virtual_filesystem_read_file(vfs, "/stable", buffer,
                                                     sizeof(buffer),
                                                     &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("active bytes preserved", (int)bytes_read, 8);
    passed &= check_int("active content preserved",
                        memcmp(buffer, "preserve", 8), 0);
    virtual_filesystem_manager_shutdown(&vfs);
    remove_test_directory("vfs-test/shadow.vfs.b");
    passed &= check_int("reopen after failed commit",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("old committed state remains",
                        virtual_filesystem_read_file(vfs, "/stable", buffer,
                                                     sizeof(buffer),
                                                     &bytes_read),
                        VFS_RESULT_OK);
    passed &= check_int("old committed bytes", (int)bytes_read, 8);
    virtual_filesystem_manager_shutdown(&vfs);
    return passed;
}

static int test_capacity_and_errors(void)
{
    VirtualFileSystemManager *vfs = NULL;
    uint8_t data[SHADOW_VFS_BLOCK_SIZE_BYTES];
    int passed = 1;

    memset(data, 0x5A, sizeof(data));
    passed &= check_int("open capacity", virtual_filesystem_manager_initialize(
                            &vfs, test_image), VFS_RESULT_OK);
    passed &= check_int("format", virtual_filesystem_format(vfs),
                        VFS_RESULT_OK);
    passed &= check_int("create zero file",
                        virtual_filesystem_create_file(vfs, "/empty"),
                        VFS_RESULT_OK);
    passed &= check_int("zero size append",
                        virtual_filesystem_append_file(vfs, "/empty", NULL, 0),
                        VFS_RESULT_OK);
    passed &= check_int("write 4K",
                        virtual_filesystem_write_file(vfs, "/empty",
                                                      data, sizeof(data)),
                        VFS_RESULT_OK);
    passed &= check_int("duplicate",
                        virtual_filesystem_create_file(vfs, "/empty"),
                        VFS_RESULT_ALREADY_EXISTS);
    passed &= check_int("invalid traversal",
                        virtual_filesystem_change_directory(vfs, "../../../x"),
                        VFS_RESULT_INVALID_PATH);
    passed &= check_int("invalid name",
                        virtual_filesystem_create_file(vfs, "/bad\\name"),
                        VFS_RESULT_INVALID_NAME);
    passed &= check_int("oversize",
                        virtual_filesystem_write_file(vfs, "/empty",
                                                      data, SIZE_MAX),
                        VFS_RESULT_INVALID_ARGUMENT);
    passed &= check_int("integrity after failures",
                        virtual_filesystem_check_integrity(vfs),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    return passed;
}

static int test_corruption_recovery(void)
{
    VirtualFileSystemManager *vfs = NULL;
    FILE *file;
    int passed = 1;

    passed &= check_int("open before corrupt",
                        virtual_filesystem_manager_initialize(
                            &vfs, test_image),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    file = fopen("vfs-test/shadow.vfs.a", "rb");
    if (file != NULL) {
        fclose(file);
        file = fopen("vfs-test/shadow.vfs.a", "ab");
        if (file != NULL) {
            fputc(0, file);
            fclose(file);
        }
    }
    passed &= check_int("one valid one damaged",
                        virtual_filesystem_manager_initialize(
                            &vfs, test_image),
                        VFS_RESULT_OK);
    if (vfs != NULL) {
        virtual_filesystem_manager_shutdown(&vfs);
    }
    remove_test_files();
    passed &= check_int("both absent fresh",
                        virtual_filesystem_manager_initialize(
                            &vfs, test_image),
                        VFS_RESULT_OK);
    if (vfs != NULL) {
        virtual_filesystem_manager_shutdown(&vfs);
    }
    file = fopen("vfs-test/shadow.vfs.a", "wb");
    if (file != NULL) {
        fputs("bad", file);
        fclose(file);
    }
    file = fopen("vfs-test/shadow.vfs.b", "wb");
    if (file != NULL) {
        fputs("bad", file);
        fclose(file);
    }
    vfs = NULL;
    passed &= check_int("both corrupt fail",
                        virtual_filesystem_manager_initialize(
                            &vfs, test_image),
                        VFS_RESULT_IMAGE_CORRUPT);
    passed &= check_int("no manager after corrupt", vfs == NULL, 1);
    remove_test_files();
    return passed;
}

static int test_invalid_parent_corruption(void)
{
    VirtualFileSystemManager *vfs = NULL;
    int passed = 1;

    remove_test_files();
    CREATE_TEST_DIRECTORY(test_base);
    passed &= check_int("invalid-parent setup",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("invalid-parent dir 1",
                        virtual_filesystem_create_directory(vfs, "/a"),
                        VFS_RESULT_OK);
    passed &= check_int("invalid-parent dir 2",
                        virtual_filesystem_create_directory(vfs, "/a/b"),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    passed &= check_int("invalid-parent image edit",
                        corrupt_both_slots(SHADOW_VFS_RECORD_CAPACITY, 0, 0),
                        1);
    passed &= check_int("invalid parent rejected",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_IMAGE_CORRUPT);

    remove_test_files();
    passed &= check_int("ancestry-cycle setup",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("ancestry-cycle dir 1",
                        virtual_filesystem_create_directory(vfs, "/a"),
                        VFS_RESULT_OK);
    passed &= check_int("ancestry-cycle dir 2",
                        virtual_filesystem_create_directory(vfs, "/a/b"),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    passed &= check_int("ancestry-cycle image edit",
                        corrupt_both_slots(2, 1, 1), 1);
    passed &= check_int("cyclic ancestry rejected",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_IMAGE_CORRUPT);
    return passed;
}

static int test_unsupported_and_failed_initial_commit(void)
{
    VirtualFileSystemManager *vfs = NULL;
    FILE *file;
    uint8_t version[4];
    int passed = 1;

    remove_test_files();
    passed &= check_int("unsupported setup",
                        virtual_filesystem_manager_initialize(
                            &vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("unsupported older slot setup",
                        virtual_filesystem_create_file(vfs, "/newer"),
                        VFS_RESULT_OK);
    if (vfs != NULL) {
        virtual_filesystem_manager_shutdown(&vfs);
    }
    file = fopen("vfs-test/shadow.vfs.b", "r+b");
    if (file != NULL) {
        fseek(file, 4, SEEK_SET);
        version[0] = 99;
        version[1] = 0;
        version[2] = 0;
        version[3] = 0;
        fwrite(version, 1, sizeof(version), file);
        fclose(file);
    }
    passed &= check_int("unsupported version",
                        virtual_filesystem_manager_initialize(
                            &vfs, test_image),
                        VFS_RESULT_IMAGE_INCOMPATIBLE);
    if (vfs != NULL) {
        virtual_filesystem_manager_shutdown(&vfs);
    }
    remove_test_files();
    passed &= check_int("failed initial commit",
                        virtual_filesystem_manager_initialize(
                            &vfs, "missing-vfs-directory/shadow.vfs"),
                        VFS_RESULT_PERMISSION_DENIED);
    passed &= check_int("failed commit no manager", vfs == NULL, 1);
    return passed;
}

static int test_generation_overflow(void)
{
    VirtualFileSystemManager *vfs = NULL;
    int passed = 1;

    remove_test_files();
    CREATE_TEST_DIRECTORY(test_base);
    passed &= check_int("overflow setup",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("overflow file creation",
                        virtual_filesystem_create_file(vfs, "/state"),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    passed &= check_int("set maximum generation",
                        write_header_u64("vfs-test/shadow.vfs.b", 8,
                                         UINT64_MAX),
                        1);
    passed &= check_int("overflow reopen",
                        virtual_filesystem_manager_initialize(&vfs, test_image),
                        VFS_RESULT_OK);
    passed &= check_int("generation overflow rejected",
                        virtual_filesystem_create_file(vfs, "/rejected"),
                        VFS_RESULT_GENERATION_EXHAUSTED);
    passed &= check_int("state integrity at overflow",
                        virtual_filesystem_check_integrity(vfs),
                        VFS_RESULT_OK);
    virtual_filesystem_manager_shutdown(&vfs);
    return passed;
}

static int test_unreadable_slot_is_not_absent(void)
{
    VirtualFileSystemManager *vfs = NULL;
    VfsResult result;
    int passed = 1;

    remove_test_files();
    CREATE_TEST_DIRECTORY(test_base);
    passed &= check_int("slot error fixture",
                        CREATE_TEST_DIRECTORY("vfs-test/shadow.vfs.a"), 0);
    result = virtual_filesystem_manager_initialize(&vfs, test_image);
    passed &= check_int("slot read failure does not format",
                        result == VFS_RESULT_PERMISSION_DENIED
                            || result == VFS_RESULT_PERSISTENCE
                            || result == VFS_RESULT_IMAGE_CORRUPT,
                        1);
    passed &= check_int("slot read failure leaves manager null",
                        vfs == NULL, 1);
    remove_test_directory("vfs-test/shadow.vfs.a");
    remove_test_files();
    return passed;
}

int main(void)
{
    int passed = 1;
    remove_test_files();
    passed &= test_basic_operations();
    passed &= test_persistence();
    passed &= test_output_sizes_and_trailing_separators();
    passed &= test_long_name_and_generation_across_restarts();
    passed &= test_failed_commit_preserves_state();
    passed &= test_capacity_and_errors();
    passed &= test_corruption_recovery();
    passed &= test_invalid_parent_corruption();
    passed &= test_unsupported_and_failed_initial_commit();
    passed &= test_generation_overflow();
    passed &= test_unreadable_slot_is_not_absent();
    remove_test_files();
#ifdef _WIN32
    _rmdir(test_base);
#else
    rmdir(test_base);
#endif
    if (!passed) {
        fputs("Virtual filesystem test failures.\n", stderr);
        return 1;
    }
    puts("Virtual filesystem tests passed.");
    return 0;
}

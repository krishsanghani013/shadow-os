#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "logger.h"
#include "virtual_filesystem_commands.h"

static int fs_command_handler(ShellCommandContext *context, int argc,
                              char *const argv[]);

static const ShellCommandDefinition fs_command = {
    {
        "fs",
        "Manage the persistent simulated virtual filesystem",
        "fs [help|info|format|ls|mkdir|rmdir|cd|pwd|touch|write|append|cat|rm|stat|tree|storage]",
        0,
        SHADOW_MAX_ARGUMENTS - 1
    },
    fs_command_handler
};

int virtual_filesystem_commands_register(ShellCommandRegistry *registry)
{
    return shell_command_register(registry, &fs_command);
}

static int print_vfs_error(VfsResult result)
{
    fprintf(stderr, "Error: %s.\n", virtual_filesystem_result_name(result));
    return 0;
}

static int print_help(void)
{
    puts("Virtual filesystem commands:");
    puts("  fs info");
    puts("  fs format | fs format confirm");
    puts("  fs ls [directory]");
    puts("  fs mkdir <directory>");
    puts("  fs rmdir <directory>");
    puts("  fs cd [directory]");
    puts("  fs pwd");
    puts("  fs touch <filename>");
    puts("  fs write <filename> <content>");
    puts("  fs append <filename> <content>");
    puts("  fs cat <filename>");
    puts("  fs rm <filename>");
    puts("  fs stat <path>");
    puts("  fs tree [directory]");
    puts("  fs storage");
    puts("Double quotes group content into one shell argument.");
    return 1;
}

static int fs_command_handler(ShellCommandContext *context, int argc,
                              char *const argv[])
{
    VirtualFileSystemManager *manager;
    VfsResult result;

    if (context == NULL || context->virtual_filesystem_manager == NULL) {
        fputs("Error: virtual filesystem subsystem is unavailable.\n", stderr);
        return 0;
    }
    manager = context->virtual_filesystem_manager;

    if (argc == 1 || (argc == 2 && strcmp(argv[1], "info") == 0)
        || (argc == 2 && strcmp(argv[1], "help") == 0)) {
        if (argc == 2 && strcmp(argv[1], "info") == 0) {
            VfsStatistics statistics;
            result = virtual_filesystem_get_statistics(manager, &statistics);
            if (result != VFS_RESULT_OK) {
                return print_vfs_error(result);
            }
            puts("SHADOW OS virtual filesystem");
            printf("  Total capacity: %llu bytes\n",
                   (unsigned long long)statistics.total_capacity_bytes);
            printf("  Block size: %u bytes\n",
                   SHADOW_VFS_BLOCK_SIZE_BYTES);
            printf("  Metadata records: %u\n",
                   SHADOW_VFS_RECORD_CAPACITY);
            printf("  Files: %llu\n",
                   (unsigned long long)statistics.total_files);
            printf("  Directories: %llu\n",
                   (unsigned long long)statistics.total_directories);
            return 1;
        }
        if (argc == 1) {
            puts("SHADOW OS simulated virtual filesystem");
            puts("Use 'fs help' for available filesystem commands.");
            return 1;
        }
        return print_help();
    }
    if (argc == 2 && strcmp(argv[1], "format") == 0) {
        fputs("Error: formatting requires 'fs format confirm'.\n", stderr);
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "format") == 0
        && strcmp(argv[2], "confirm") == 0) {
        result = virtual_filesystem_format(manager);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("Virtual filesystem formatted.");
        logger_write(LOG_LEVEL_INFO, "Virtual filesystem formatted");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "format") == 0) {
        fputs("Error: usage: fs format confirm\n", stderr);
        return 0;
    }
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "ls") == 0) {
        char buffer[4096];
        size_t required;
        result = virtual_filesystem_list_directory(
            manager, argc == 3 ? argv[2] : NULL,
            buffer, sizeof(buffer), &required);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        if (required == 1) {
            puts("(empty directory)");
        } else {
            fputs(buffer, stdout);
            if (buffer[required - 2] != '\n') {
                putchar('\n');
            }
        }
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "mkdir") == 0) {
        result = virtual_filesystem_create_directory(manager, argv[2]);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("Directory created.");
        logger_write(LOG_LEVEL_INFO, "VFS directory created");
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "rmdir") == 0) {
        result = virtual_filesystem_remove_directory(manager, argv[2]);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("Directory removed.");
        logger_write(LOG_LEVEL_INFO, "VFS directory removed");
        return 1;
    }
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "cd") == 0) {
        result = virtual_filesystem_change_directory(
            manager, argc == 3 ? argv[2] : "/");
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("Current directory changed.");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "pwd") == 0) {
        char buffer[SHADOW_VFS_PATH_MAX + 1U];
        size_t required;
        result = virtual_filesystem_get_working_directory(
            manager, buffer, sizeof(buffer), &required);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts(buffer);
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "touch") == 0) {
        result = virtual_filesystem_create_file(manager, argv[2]);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("File created.");
        logger_write(LOG_LEVEL_INFO, "VFS file created");
        return 1;
    }
    if (argc == 4 && strcmp(argv[1], "write") == 0) {
        size_t length = strlen(argv[3]);
        result = virtual_filesystem_write_file(manager, argv[2],
                                               argv[3], length);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("File written.");
        logger_write(LOG_LEVEL_INFO, "VFS file written");
        return 1;
    }
    if (argc == 4 && strcmp(argv[1], "append") == 0) {
        size_t length = strlen(argv[3]);
        result = virtual_filesystem_append_file(manager, argv[2],
                                                argv[3], length);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("File appended.");
        logger_write(LOG_LEVEL_INFO, "VFS file appended");
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "cat") == 0) {
        uint8_t *buffer =
            (uint8_t *)malloc((size_t)SHADOW_VFS_CAPACITY_BYTES);
        size_t bytes_read;
        if (buffer == NULL) {
            fputs("Error: unable to allocate shell read buffer.\n", stderr);
            return 0;
        }
        result = virtual_filesystem_read_file(manager, argv[2], buffer,
                                              (size_t)SHADOW_VFS_CAPACITY_BYTES,
                                              &bytes_read);
        if (result != VFS_RESULT_OK) {
            free(buffer);
            return print_vfs_error(result);
        }
        if (bytes_read > 0) {
            fwrite(buffer, 1, bytes_read, stdout);
        }
        putchar('\n');
        free(buffer);
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "rm") == 0) {
        result = virtual_filesystem_delete_file(manager, argv[2]);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        puts("File removed.");
        logger_write(LOG_LEVEL_INFO, "VFS file removed");
        return 1;
    }
    if (argc == 3 && strcmp(argv[1], "stat") == 0) {
        VfsMetadata metadata;
        result = virtual_filesystem_get_metadata(manager, argv[2],
                                                 &metadata);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        printf("Type: %s\n",
               virtual_filesystem_object_type_name(metadata.type));
        printf("Name: %s\n", metadata.name);
        printf("Size: %llu bytes\n",
               (unsigned long long)metadata.size_bytes);
        printf("Allocated blocks: %llu\n",
               (unsigned long long)metadata.allocated_blocks);
        printf("Parent record: %u\n",
               (unsigned)metadata.parent_record_id);
        printf("Created: %llu\n",
               (unsigned long long)metadata.created_at);
        printf("Modified: %llu\n",
               (unsigned long long)metadata.modified_at);
        return 1;
    }
    if ((argc == 2 || argc == 3) && strcmp(argv[1], "tree") == 0) {
        char buffer[8192];
        size_t required;
        result = virtual_filesystem_tree(
            manager, argc == 3 ? argv[2] : NULL,
            buffer, sizeof(buffer), &required);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        fputs(buffer, stdout);
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "storage") == 0) {
        VfsStatistics statistics;
        result = virtual_filesystem_get_statistics(manager, &statistics);
        if (result != VFS_RESULT_OK) {
            return print_vfs_error(result);
        }
        printf("VFS storage: %llu/%llu bytes used\n",
               (unsigned long long)statistics.used_capacity_bytes,
               (unsigned long long)statistics.total_capacity_bytes);
        printf("Blocks: %llu used, %llu free\n",
               (unsigned long long)statistics.used_blocks,
               (unsigned long long)statistics.free_blocks);
        return 1;
    }
    fputs("Error: invalid filesystem command. Use 'fs help'.\n", stderr);
    return 0;
}

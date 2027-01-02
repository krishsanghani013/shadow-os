cmake_minimum_required(VERSION 3.16)

project(shadow_os VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_executable(shadow_os
    src/main.c
    src/kernel/kernel.c
    src/logger/logger.c
    src/shell/shell.c
    src/shell/parser.c
    src/shell/history.c
    src/shell/command.c
    src/process/process_manager.c
    src/process/process_commands.c
    src/process/process_lifecycle.c
    src/memory/memory_manager.c
    src/memory/memory_commands.c
    src/memory/virtual_memory.c
    src/memory/virtual_memory_commands.c
    src/filesystem/virtual_filesystem.c
    src/filesystem/vfs_blocks.c
    src/filesystem/vfs_storage.c
    src/filesystem/virtual_filesystem_commands.c
    src/scheduler/scheduler.c
    src/scheduler/scheduler_commands.c
)

target_include_directories(shadow_os PRIVATE include)

if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    target_compile_options(shadow_os PRIVATE -Wall -Wextra -Wpedantic)
elseif(MSVC)
    target_compile_options(shadow_os PRIVATE /W4)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(test_shell_parser
        tests/test_shell_parser.c
        src/shell/parser.c
    )
    target_include_directories(test_shell_parser PRIVATE include)

    add_executable(test_history
        tests/test_history.c
        src/shell/history.c
    )
    target_include_directories(test_history PRIVATE include)

    add_executable(test_command_registry
        tests/test_command_registry.c
        src/shell/command.c
        src/shell/history.c
        src/kernel/kernel.c
        src/logger/logger.c
        src/process/process_manager.c
        src/process/process_lifecycle.c
        src/memory/memory_manager.c
        src/memory/virtual_memory.c
        src/filesystem/virtual_filesystem.c
        src/filesystem/vfs_blocks.c
        src/filesystem/vfs_storage.c
    )
    target_include_directories(test_command_registry PRIVATE include)

    add_executable(test_process_manager
        tests/test_process_manager.c
        src/process/process_manager.c
        src/logger/logger.c
    )
    target_include_directories(test_process_manager PRIVATE include)

    add_executable(test_scheduler
        tests/test_scheduler.c
        src/scheduler/scheduler.c
        src/process/process_manager.c
        src/logger/logger.c
    )
    target_include_directories(test_scheduler PRIVATE include)

    add_executable(test_memory_manager
        tests/test_memory_manager.c
        src/memory/memory_manager.c
        src/process/process_manager.c
        src/logger/logger.c
    )
    target_include_directories(test_memory_manager PRIVATE include)

    add_executable(test_process_lifecycle
        tests/test_process_lifecycle.c
        src/process/process_lifecycle.c
        src/process/process_manager.c
        src/memory/memory_manager.c
        src/memory/virtual_memory.c
        src/logger/logger.c
    )
    target_include_directories(test_process_lifecycle PRIVATE include)

    add_executable(test_virtual_memory
        tests/test_virtual_memory.c
        src/memory/virtual_memory.c
        src/process/process_lifecycle.c
        src/process/process_manager.c
        src/memory/memory_manager.c
        src/logger/logger.c
    )
    target_include_directories(test_virtual_memory PRIVATE include)

    add_executable(test_virtual_filesystem
        tests/test_virtual_filesystem.c
        src/filesystem/virtual_filesystem.c
        src/filesystem/vfs_blocks.c
        src/filesystem/vfs_storage.c
        src/logger/logger.c
    )
    target_include_directories(test_virtual_filesystem PRIVATE
        include
        src/filesystem
    )

    if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        target_compile_options(test_shell_parser PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(test_history PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(test_command_registry PRIVATE
            -Wall -Wextra -Wpedantic
        )
        target_compile_options(test_process_manager PRIVATE
            -Wall -Wextra -Wpedantic
        )
        target_compile_options(test_scheduler PRIVATE
            -Wall -Wextra -Wpedantic
        )
        target_compile_options(test_memory_manager PRIVATE
            -Wall -Wextra -Wpedantic
        )
        target_compile_options(test_process_lifecycle PRIVATE
            -Wall -Wextra -Wpedantic
        )
        target_compile_options(test_virtual_memory PRIVATE
            -Wall -Wextra -Wpedantic
        )
        target_compile_options(test_virtual_filesystem PRIVATE
            -Wall -Wextra -Wpedantic
        )
    elseif(MSVC)
        target_compile_options(test_shell_parser PRIVATE /W4)
        target_compile_options(test_history PRIVATE /W4)
        target_compile_options(test_command_registry PRIVATE /W4)
        target_compile_options(test_process_manager PRIVATE /W4)
        target_compile_options(test_scheduler PRIVATE /W4)
        target_compile_options(test_memory_manager PRIVATE /W4)
        target_compile_options(test_process_lifecycle PRIVATE /W4)
        target_compile_options(test_virtual_memory PRIVATE /W4)
        target_compile_options(test_virtual_filesystem PRIVATE /W4)
    endif()

    add_test(NAME shell_parser COMMAND test_shell_parser)
    add_test(NAME shell_history COMMAND test_history)
    add_test(NAME shell_command_registry COMMAND test_command_registry)
    add_test(NAME process_manager COMMAND test_process_manager)
    add_test(NAME scheduler COMMAND test_scheduler)
    add_test(NAME memory_manager COMMAND test_memory_manager)
    add_test(NAME process_lifecycle COMMAND test_process_lifecycle)
    add_test(NAME virtual_memory COMMAND test_virtual_memory)
    add_test(NAME virtual_filesystem COMMAND test_virtual_filesystem)

    # Keep integration logs isolated from the application's project-root log.
    set(SHADOW_OS_TEST_WORKING_DIRECTORY
        "${CMAKE_CURRENT_BINARY_DIR}/shell-test-runtime")
    file(MAKE_DIRECTORY "${SHADOW_OS_TEST_WORKING_DIRECTORY}/logs")
    file(MAKE_DIRECTORY "${SHADOW_OS_TEST_WORKING_DIRECTORY}/storage")
    add_test(
        NAME shell_integration
        COMMAND ${CMAKE_COMMAND}
            "-DSHADOW_OS_EXECUTABLE=$<TARGET_FILE:shadow_os>"
            "-DSHADOW_OS_TEST_WORKING_DIRECTORY=${SHADOW_OS_TEST_WORKING_DIRECTORY}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/shell_integration.cmake"
    )
endif()

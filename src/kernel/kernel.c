#include <stdio.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "config.h"
#include "kernel.h"
#include "logger.h"
#include "virtual_filesystem.h"

static uint64_t current_time_ms(void)
{
#ifdef _WIN32
    return (uint64_t)GetTickCount();
#else
    struct timespec now;

    if (timespec_get(&now, TIME_UTC) != TIME_UTC) {
        return 0;
    }
    return (uint64_t)now.tv_sec * UINT64_C(1000)
        + (uint64_t)now.tv_nsec / UINT64_C(1000000);
#endif
}

static void boot_step(const char *description)
{
    printf("  [ OK ] %s\n", description);
    logger_write(LOG_LEVEL_INFO, description);
}

const char *kernel_state_name(KernelState state)
{
    switch (state) {
    case KERNEL_STATE_OFF:
        return "OFF";
    case KERNEL_STATE_INITIALIZING:
        return "INITIALIZING";
    case KERNEL_STATE_RUNNING:
        return "RUNNING";
    case KERNEL_STATE_SHUTTING_DOWN:
        return "SHUTTING DOWN";
    case KERNEL_STATE_FAILED:
        return "FAILED";
    default:
        return "UNKNOWN";
    }
}

int kernel_initialize(Kernel *kernel)
{
    if (kernel == NULL) {
        fputs("Kernel initialization failed: invalid kernel instance.\n", stderr);
        return 0;
    }

    memset(kernel, 0, sizeof(*kernel));
    kernel->state = KERNEL_STATE_INITIALIZING;

    if (!logger_initialize(SHADOW_LOG_PATH)) {
        kernel->state = KERNEL_STATE_FAILED;
        fprintf(stderr, "Kernel initialization failed: could not open %s.\n",
                SHADOW_LOG_PATH);
        return 0;
    }
    if (process_manager_initialize(&kernel->process_manager)
        != PROCESS_RESULT_OK) {
        kernel->state = KERNEL_STATE_FAILED;
        logger_write(LOG_LEVEL_ERROR, "Process manager initialization failed");
        logger_close();
        return 0;
    }
    if (memory_manager_initialize(&kernel->memory_manager)
        != MEMORY_RESULT_OK) {
        kernel->state = KERNEL_STATE_FAILED;
        logger_write(LOG_LEVEL_ERROR, "Memory manager initialization failed");
        process_manager_shutdown(&kernel->process_manager);
        logger_close();
        return 0;
    }
    if (virtual_memory_manager_initialize(
            &kernel->virtual_memory_manager, &kernel->process_manager)
        != VM_RESULT_OK) {
        kernel->state = KERNEL_STATE_FAILED;
        logger_write(LOG_LEVEL_ERROR,
                     "Virtual-memory manager initialization failed");
        memory_manager_shutdown(&kernel->memory_manager);
        process_manager_shutdown(&kernel->process_manager);
        logger_close();
        return 0;
    }
    if (process_lifecycle_initialize_with_virtual_memory(
            &kernel->process_lifecycle, &kernel->process_manager,
            &kernel->memory_manager, &kernel->virtual_memory_manager)
        != PROCESS_RESULT_OK) {
        kernel->state = KERNEL_STATE_FAILED;
        logger_write(LOG_LEVEL_ERROR,
                     "Process lifecycle coordinator initialization failed");
        virtual_memory_manager_shutdown(&kernel->virtual_memory_manager);
        memory_manager_shutdown(&kernel->memory_manager);
        process_manager_shutdown(&kernel->process_manager);
        logger_close();
        return 0;
    }
    if (virtual_filesystem_manager_initialize(
            &kernel->virtual_filesystem_manager,
            SHADOW_VFS_IMAGE_BASE_PATH) != VFS_RESULT_OK) {
        kernel->state = KERNEL_STATE_FAILED;
        logger_write(LOG_LEVEL_ERROR,
                     "Virtual filesystem initialization failed");
        process_lifecycle_shutdown(&kernel->process_lifecycle);
        virtual_memory_manager_shutdown(&kernel->virtual_memory_manager);
        memory_manager_shutdown(&kernel->memory_manager);
        process_manager_shutdown(&kernel->process_manager);
        logger_close();
        return 0;
    }

    printf("\n%s v%s\n", SHADOW_OS_NAME, SHADOW_OS_VERSION);
    puts("Simulated operating system startup");
    boot_step("Initializing system core");
    boot_step("Detecting simulated host environment");
    boot_step("Initializing event logger");
    boot_step("Initializing process manager");
    boot_step("Initializing simulated memory manager");
    boot_step("Initializing virtual-memory manager");
    boot_step("Initializing virtual filesystem");
    boot_step("Starting command interpreter");

    kernel->boot_time_ms = current_time_ms();
    kernel->state = KERNEL_STATE_RUNNING;
    logger_write(LOG_LEVEL_INFO, "System initialization complete");
    puts("\nSYSTEM INITIALIZATION COMPLETE\n");
    return 1;
}

void kernel_shutdown(Kernel *kernel)
{
    if (kernel == NULL || kernel->state != KERNEL_STATE_RUNNING) {
        return;
    }

    kernel->state = KERNEL_STATE_SHUTTING_DOWN;
    logger_write(LOG_LEVEL_INFO, "System shutdown requested");
    process_lifecycle_shutdown(&kernel->process_lifecycle);
    virtual_memory_manager_shutdown(&kernel->virtual_memory_manager);
    memory_manager_shutdown(&kernel->memory_manager);
    virtual_filesystem_manager_shutdown(
        &kernel->virtual_filesystem_manager);
    process_manager_shutdown(&kernel->process_manager);
    puts("\nSHADOW OS is shutting down.");
    kernel->state = KERNEL_STATE_OFF;
    logger_write(LOG_LEVEL_INFO, "System stopped");
    logger_close();
}

int kernel_restart(Kernel *kernel)
{
    if (kernel == NULL || kernel->state != KERNEL_STATE_RUNNING) {
        fputs("Restart failed: the system is not running.\n", stderr);
        return 0;
    }

    kernel_shutdown(kernel);
    return kernel_initialize(kernel);
}

uint64_t kernel_uptime_ms(const Kernel *kernel)
{
    uint64_t now;

    if (kernel == NULL || kernel->state != KERNEL_STATE_RUNNING) {
        return 0;
    }

    now = current_time_ms();
#ifdef _WIN32
    return (uint64_t)((uint32_t)now - (uint32_t)kernel->boot_time_ms);
#else
    if (now < kernel->boot_time_ms) {
        return 0;
    }
    return now - kernel->boot_time_ms;
#endif
}

/*
 * Project Tsukasa — Bounded process, thread, futex, and mapping endurance test
 *
 * Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
 *
 * Project Tsukasa was created and is maintained by frosty (@enafrosty).
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. See the top-level LICENSE file.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define PROCESS_CYCLES 10000
#define THREAD_CYCLES 10000
#define FUTEX_OPS_PER_THREAD 100
#define MAP_CYCLES 10000
#define PROGRESS_INTERVAL 1000
#define PAGE_SIZE 4096u
#define THREAD_STACK_SIZE (4u * PAGE_SIZE)

typedef struct endurance_thread {
    volatile uint32_t futex_word;
    volatile uint32_t operations;
} endurance_thread_t;

static int endurance_thread_fn(void *opaque)
{
    endurance_thread_t *ctx = (endurance_thread_t *)opaque;
    for (uint32_t i = 0; i < FUTEX_OPS_PER_THREAD; i++) {
        long rc = tsk_futex(&ctx->futex_word, FUTEX_WAKE, 1u, NULL, NULL, 0u);
        if (rc != 0)
            return 1;
        __atomic_add_fetch(&ctx->operations, 1u, __ATOMIC_RELAXED);
    }
    return 0;
}

static int run_process_cycles(void)
{
    for (int i = 0; i < PROCESS_CYCLES; i++) {
        pid_t pid = fork();
        if (pid < 0)
            return -1;
        if (pid == 0) {
            volatile uint8_t *region = mmap(NULL, 8u * PAGE_SIZE,
                PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (region == MAP_FAILED)
                _exit(21);
            for (uint32_t p = 0; p < 8u * PAGE_SIZE; p += PAGE_SIZE)
                region[p] = (uint8_t)(i + (int)p);
            if (munmap((void *)region, 8u * PAGE_SIZE) != 0)
                _exit(22);
            _exit(0);
        }

        int status = 0;
        if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
            WEXITSTATUS(status) != 0)
            return -1;
        if (((i + 1) % PROGRESS_INTERVAL) == 0)
            dprintf(1, "[testdrv] process teardown progress %d/%d\n", i + 1, PROCESS_CYCLES);
    }
    return 0;
}

static int run_thread_cycles(void)
{
    for (int i = 0; i < THREAD_CYCLES; i++) {
        void *stack = mmap(NULL, THREAD_STACK_SIZE, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (stack == MAP_FAILED)
            return -1;

        endurance_thread_t ctx = {0};
        int parent_tid = 0;
        int child_tid = 0;
        int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
                    CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_SETTID |
                    CLONE_CHILD_CLEARTID;
        int tid = tsk_clone(endurance_thread_fn,
                            (uint8_t *)stack + THREAD_STACK_SIZE,
                            flags, &ctx, &parent_tid, NULL, &child_tid);
        if (tid <= 0) {
            (void)munmap(stack, THREAD_STACK_SIZE);
            return -1;
        }

        for (;;) {
            int current_tid = __atomic_load_n(&child_tid, __ATOMIC_ACQUIRE);
            if (current_tid == 0)
                break;
            (void)tsk_futex((volatile uint32_t *)&child_tid, FUTEX_WAIT,
                            (uint32_t)current_tid, NULL, NULL, 0u);
        }

        int ok = __atomic_load_n(&ctx.operations, __ATOMIC_RELAXED) ==
                 FUTEX_OPS_PER_THREAD && parent_tid == tid;
        if (munmap(stack, THREAD_STACK_SIZE) != 0 || !ok)
            return -1;
        if (((i + 1) % PROGRESS_INTERVAL) == 0)
            dprintf(1, "[testdrv] thread teardown progress %d/%d\n", i + 1, THREAD_CYCLES);
    }
    return 0;
}

static int run_mapping_cycles(void)
{
    for (int i = 0; i < MAP_CYCLES; i++) {
        volatile uint8_t *region = mmap(NULL, 16u * PAGE_SIZE,
            PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (region == MAP_FAILED)
            return -1;
        region[(uint32_t)i % (16u * PAGE_SIZE)] = (uint8_t)i;
        if (munmap((void *)region, 16u * PAGE_SIZE) != 0)
            return -1;
        if (((i + 1) % PROGRESS_INTERVAL) == 0)
            dprintf(1, "[testdrv] mapping teardown progress %d/%d\n", i + 1, MAP_CYCLES);
    }
    return 0;
}

static int run_futex_negative_checks(void)
{
    volatile uint32_t word = 0;
    errno = 0;
    if (tsk_futex(&word, 99, 0u, NULL, NULL, 0u) != -1 || errno != ENOSYS)
        return -1;
    errno = 0;
    if (tsk_futex((volatile uint32_t *)((volatile uint8_t *)&word + 1),
                  FUTEX_WAIT, 0u, NULL, NULL, 0u) != -1 || errno != EINVAL)
        return -1;
    return 0;
}

static void poweroff(void)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a"(ret)
                      : "a"(169L), "D"(0L), "S"(0L), "d"(1L)
                      : "rcx", "r11", "memory");
    (void)ret;
    for (;;)
        sched_yield();
}

static void setup_stdio(void)
{
    int fd = open("/dev/tty0", O_RDWR);
    if (fd < 0)
        fd = open("/dev/tty0", O_WRONLY);
    if (fd < 0)
        fd = open("/dev/ttyS0", O_RDWR);
    if (fd < 0)
        fd = open("/dev/console", O_RDWR);
    if (fd >= 0) {
        dup2(fd, 0);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2)
            close(fd);
    }
}

int main(void)
{
    int failures = 0;
    setup_stdio();
    dprintf(1, "[testdrv] Bounded endurance runner started\n");

    if (run_process_cycles() == 0)
        dprintf(1, "[TEST] endurance_process_teardown (%d cycles) PASS\n", PROCESS_CYCLES);
    else {
        dprintf(1, "[TEST] endurance_process_teardown FAIL\n");
        failures++;
    }

    if (run_thread_cycles() == 0)
        dprintf(1, "[TEST] endurance_thread_futex_teardown (%d threads, %d futex wakes) PASS\n",
                THREAD_CYCLES, THREAD_CYCLES * FUTEX_OPS_PER_THREAD);
    else {
        dprintf(1, "[TEST] endurance_thread_futex_teardown FAIL\n");
        failures++;
    }

    if (run_mapping_cycles() == 0)
        dprintf(1, "[TEST] endurance_mapping_reuse (%d cycles) PASS\n", MAP_CYCLES);
    else {
        dprintf(1, "[TEST] endurance_mapping_reuse FAIL\n");
        failures++;
    }

    if (run_futex_negative_checks() == 0)
        dprintf(1, "[TEST] endurance_futex_rejections PASS\n");
    else {
        dprintf(1, "[TEST] endurance_futex_rejections FAIL\n");
        failures++;
    }

    dprintf(1, "[testdrv] Endurance result: %d failure(s)\n", failures);
    dprintf(1, "[TEST] ALL DONE\n");
    poweroff();
    return failures;
}

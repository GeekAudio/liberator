/*
 * netif_process.h
 * RTW89 for macOS
 *
 * Private POSIX tool runner for host_netif.c.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef RTW_NETIF_PROCESS_H
#define RTW_NETIF_PROCESS_H
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static uint64_t rtw_process_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

static int rtw_process_wait(pid_t pid, unsigned limit_ms, int *status)
{
    uint64_t begin = rtw_process_ms();
    if (pid <= 0 || !status || !begin || !limit_ms) return EINVAL;
    for (;;) {
        pid_t w = waitpid(pid, status, WNOHANG);
        if (w == pid) return 0;
        if (w < 0 && errno != EINTR) return errno;
        uint64_t now = rtw_process_ms();
        if (!now || now < begin || now - begin >= limit_ms) {
            (void)kill(pid, SIGKILL);
            do { w = waitpid(pid, status, 0); } while (w < 0 && errno == EINTR);
            return ETIMEDOUT;
        }
        struct timespec pause = {0, 10000000};
        (void)nanosleep(&pause, NULL);
    }
}
static int rtw_process_spawn(const char *const argv[], int outfd, pid_t *pid)
{
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t attr;
    int rc, safe_fd;
    char *const env[] = { "PATH=/usr/bin:/bin:/usr/sbin:/sbin", "LC_ALL=C", NULL };
    if (!argv || !argv[0] || argv[0][0] != '/' || outfd < 0 || !pid) return EINVAL;
    *pid = -1;

    safe_fd = fcntl(outfd, F_DUPFD, 3);
    if (safe_fd < 0) return errno;
    if (fcntl(safe_fd,F_SETFD,FD_CLOEXEC) < 0) { rc=errno; close(safe_fd); return rc; }
    if ((rc = posix_spawn_file_actions_init(&fa))) { close(safe_fd); return rc; }
    if ((rc = posix_spawnattr_init(&attr))) {
        posix_spawn_file_actions_destroy(&fa); close(safe_fd); return rc;
    }
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    rc = posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
#endif
    if (!rc) rc = posix_spawn_file_actions_addopen(&fa, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    if (!rc) rc = posix_spawn_file_actions_adddup2(&fa, safe_fd, STDOUT_FILENO);
    if (!rc) rc = posix_spawn_file_actions_adddup2(&fa, safe_fd, STDERR_FILENO);
    if (!rc) rc = posix_spawn_file_actions_addclose(&fa, safe_fd);
    if (!rc) rc = posix_spawn(pid, argv[0], &fa, &attr, (char *const *)argv, env);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    close(safe_fd);
    return rc;
}
static int rtw_process_capture(const char *const argv[], char *buf, size_t cap, unsigned limit_ms)
{
    FILE *file;
    pid_t pid;
    int rc, status = 0, fd;
    size_t n;
    if (!buf || cap < 2) return EINVAL;
    buf[0] = 0;
    file = tmpfile();
    if (!file) return errno;
    fd = fileno(file);
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) { rc = errno; fclose(file); return rc; }
    rc = rtw_process_spawn(argv, fd, &pid);
    if (!rc) rc = rtw_process_wait(pid, limit_ms, &status);
    if (!rc && (!WIFEXITED(status) || WEXITSTATUS(status) != 0)) rc = EIO;
    if (!rc && fseek(file, 0, SEEK_SET)) rc = errno ? errno : EIO;
    if (!rc) {
        n = fread(buf, 1, cap - 1, file); buf[n] = 0;
        if (ferror(file)) rc = EIO;
        else if (fgetc(file) != EOF) rc = EMSGSIZE;
    }
    if (fclose(file) && !rc) rc = errno ? errno : EIO;
    return rc;
}
static int rtw_summary_number(const char **p, unsigned *v)
{
    const char *s = *p;
    unsigned n = 0, count = 0;
    while (*s >= '0' && *s <= '9') {
        unsigned d = (unsigned)(*s++ - '0');
        if (n > (UINT_MAX - d) / 10) return 0;
        n = n * 10 + d; ++count;
    }
    if (!count) return 0;
    *p = s; *v = n;
    return 1;
}

static int rtw_ping_summary(const char *buf, unsigned *sent, unsigned *got)
{
    unsigned found = 0, tx = 0, rx = 0;
    if (!buf || !sent || !got) return EINVAL;
    *sent = *got = 0;
    while (*buf) {
        const char *p = buf;
        unsigned a = 0, b = 0;
        while (*p == ' ' || *p == '\t') ++p;
        if (rtw_summary_number(&p, &a) && !strncmp(p, " packets transmitted, ", 22)) {
            p += 22;
            if (!rtw_summary_number(&p, &b) || strncmp(p, " packets received", 17)) return EIO;
            p += 17;
            if (*p && *p != ',' && *p != '\n' && *p != '\r') return EIO;
            if (!a || b > a || ++found != 1) return EIO;
            tx = a; rx = b;
        }
        buf = strchr(buf, '\n');
        if (!buf) break;
        ++buf;
    }
    if (found != 1) return EIO;
    *sent = tx; *got = rx;
    return 0;
}
#endif

/*
 * host_io.c
 * RTW89 for macOS
 *
 * The macOS half of logging, files, the environment and randomness.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <lkpi/host.h>

#define MAX_FILE_BYTES (16u << 20)
#define DUMP_KEEP 8

static int log_fd = -1;

static int log_target(void)
{
	if (log_fd >= 0)
		return log_fd;
	{
		const char *p = getenv("LKPI_LOG");

		if (p && *p) {
			int fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);

			if (fd >= 0) {
				log_fd = fd;
				return log_fd;
			}

			{
				char b[256];
				int n = snprintf(b, sizeof(b), "lkpi_host_io: $LKPI_LOG=%s could not be opened (%s) — "
						 "logging to stderr\n", p, strerror(errno));

				if (n > 0)
					(void)write(2, b, (size_t)n);
			}
		}
	}
	log_fd = 2;
	return log_fd;
}

void lkpi_host_log(const char *s, size_t n)
{
	int fd = log_target();
	size_t off = 0;

	while (off < n) {
		ssize_t w = write(fd, s + off, n - off);

		if (w > 0) {
			off += (size_t)w;
			continue;
		}
		if (w < 0 && errno == EINTR)
			continue;
		return;
	}
}

const char *lkpi_host_getenv(const char *name)
{
	return getenv(name);
}

void lkpi_host_abort(void)
{
	abort();
}

static int to_linux_errno(int e)
{
	switch (e) {
	case 0:        return 0;
	case ENOENT:   return 2;
	case EACCES:   return 13;
	case EISDIR:   return 21;
	case ENOTDIR:  return 20;
	case ENOMEM:   return 12;
	case EIO:      return 5;
	case EFBIG:    return 27;
	case ENOSPC:   return 28;
	case EINVAL:   return 22;
	case EPERM:    return 1;
	case ENXIO:    return 6;
	}
	return 5;
}

static const char *image_dir(void)
{
	static char dir[1024];
	static int done;

	if (done)
		return dir[0] ? dir : NULL;
	done = 1;
	{
		Dl_info info;

		if (dladdr((const void *)(uintptr_t)&image_dir, &info) && info.dli_fname) {
			const char *slash = strrchr(info.dli_fname, '/');

			if (slash && (size_t)(slash - info.dli_fname) < sizeof(dir)) {
				memcpy(dir, info.dli_fname, (size_t)(slash - info.dli_fname));
				dir[slash - info.dli_fname] = '\0';
			}
		}
	}
	return dir[0] ? dir : NULL;
}

static int read_whole(const char *path, void **data, size_t *len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	unsigned char *buf;
	size_t got = 0;

	if (fd < 0)
		return to_linux_errno(errno);
	if (fstat(fd, &st) != 0) {
		int e = errno;

		close(fd);
		return to_linux_errno(e);
	}
	if (!S_ISREG(st.st_mode)) {
		close(fd);
		return 21;
	}
	if ((uint64_t)st.st_size > MAX_FILE_BYTES) {
		close(fd);
		return 27;
	}
	buf = (unsigned char *)malloc((size_t)st.st_size ? (size_t)st.st_size : 1);
	if (!buf) {
		close(fd);
		return 12;
	}
	while (got < (size_t)st.st_size) {
		ssize_t r = read(fd, buf + got, (size_t)st.st_size - got);

		if (r > 0) {
			got += (size_t)r;
			continue;
		}
		if (r < 0 && errno == EINTR)
			continue;

		free(buf);
		close(fd);
		return r < 0 ? to_linux_errno(errno) : 5;
	}
	close(fd);
	*data = buf;
	*len = got;
	return 0;
}

int lkpi_host_read_file(const char *dir, const char *name, void **data, size_t *len, char *tried, size_t triedsz)
{
	const char *dirs[4];
	char resources[1024];
	unsigned n = 0, i;
	int last = 2;

	if (!name || !*name || !data || !len)
		return 22;
	*data = NULL;
	*len = 0;
	if (tried && triedsz)
		tried[0] = '\0';

	if (dir && *dir) {
		dirs[n++] = dir;
	} else {
		const char *env = getenv("LKPI_FIRMWARE_DIR");
		const char *img = image_dir();

		if (env && *env)
			dirs[n++] = env;
		if (img) {
			dirs[n++] = img;

			if (snprintf(resources, sizeof(resources), "%s/../Resources/firmware", img) > 0)
				dirs[n++] = resources;
		}
		if (n == 0)
			dirs[n++] = ".";
	}

	for (i = 0; i < n; i++) {
		char path[2048];
		int rc;

		if (snprintf(path, sizeof(path), "%s/%s", dirs[i], name) <= 0)
			continue;
		rc = read_whole(path, data, len);
		if (rc == 0)
			return 0;
		last = rc;

		if (tried && triedsz) {
			size_t have = strlen(tried);

			if (have + 2 < triedsz)
				snprintf(tried + have, triedsz - have, "%s%s", have ? ", " : "", path);
		}
	}
	return last;
}

void lkpi_host_release_file(void *data, size_t len)
{
	(void)len;
	free(data);
}

static const char *dump_dir(void)
{
	static char dir[1024];
	static int done;

	if (done)
		return dir[0] ? dir : NULL;
	done = 1;
	{
		const char *p = getenv("LKPI_DUMP_DIR");
		const char *tmp = getenv("TMPDIR");

		if (p && *p)
			snprintf(dir, sizeof(dir), "%s", p);
		else

			snprintf(dir, sizeof(dir), "%srtw89-dumps", tmp && *tmp ? tmp : "/tmp/");
	}
	if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
		char b[1200];
		int n = snprintf(b, sizeof(b), "lkpi_host_io: dump dir %s could not be created (%s) — dumps disabled\n",
				 dir, strerror(errno));

		if (n > 0)
			lkpi_host_log(b, (size_t)n);
		dir[0] = '\0';
	}
	return dir[0] ? dir : NULL;
}

static void dump_rotate(const char *dir)
{
	char names[64][256];
	unsigned count = 0;
	DIR *d = opendir(dir);
	struct dirent *e;

	if (!d)
		return;
	while ((e = readdir(d)) != NULL && count < 64) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(names[count++], sizeof(names[0]), "%s", e->d_name);
	}
	closedir(d);
	if (count <= DUMP_KEEP)
		return;

	for (unsigned i = 1; i < count; i++)
		for (unsigned j = i; j > 0 && strcmp(names[j - 1], names[j]) > 0; j--) {
			char t[256];

			memcpy(t, names[j - 1], sizeof(t));
			memcpy(names[j - 1], names[j], sizeof(t));
			memcpy(names[j], t, sizeof(t));
		}
	{
		char b[512];
		int n = snprintf(b, sizeof(b), "lkpi_host_io: %u dumps in %s, removing the %u oldest to keep %u\n",
				 count, dir, count - DUMP_KEEP, (unsigned)DUMP_KEEP);

		if (n > 0)
			lkpi_host_log(b, (size_t)n);
	}
	for (unsigned i = 0; i + DUMP_KEEP < count; i++) {
		char path[1400];

		if (snprintf(path, sizeof(path), "%s/%s", dir, names[i]) > 0)
			(void)unlink(path);
	}
}

int lkpi_host_write_dump(const char *name, const void *data, size_t len, char *path, size_t pathsz)
{
	const char *dir = dump_dir();
	char full[1600];
	int fd;
	size_t off = 0;

	if (path && pathsz)
		path[0] = '\0';
	if (!dir)
		return 28;
	dump_rotate(dir);
	if (snprintf(full, sizeof(full), "%s/%020llu-%s", dir, (unsigned long long)lkpi_host_boot_ns(),
		     name && *name ? name : "rtw89") <= 0)
		return 22;
	fd = open(full, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return to_linux_errno(errno);
	while (off < len) {
		ssize_t w = write(fd, (const unsigned char *)data + off, len - off);

		if (w > 0) {
			off += (size_t)w;
			continue;
		}
		if (w < 0 && errno == EINTR)
			continue;
		{
			int e = w < 0 ? errno : EIO;

			close(fd);
			(void)unlink(full);
			return to_linux_errno(e);
		}
	}
	close(fd);
	if (path && pathsz)
		snprintf(path, pathsz, "%s", full);
	return 0;
}

void lkpi_host_random(void *buf, size_t len)
{
	arc4random_buf(buf, len);
}

uint32_t lkpi_host_random_below(uint32_t ceil)
{

	if (ceil == 0)
		return 0;
	return arc4random_uniform(ceil);
}

/*
 * host_netif.c
 * RTW89 for macOS
 *
 * Host network interface: presents the radio link to the macOS IP stack.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/host.h>

#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <sys/stat.h>
#include <spawn.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sys_domain.h>
#include <sys/kern_control.h>
#include <sys/kern_event.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <net/if.h>
#include <net/if_utun.h>
#include <net/if_dl.h>
#include <netinet/in.h>
#include <unistd.h>

#include "netif_route_policy.h"
#include "netif_process.h"

static int
to_linux_errno(int e)
{
	switch (e) {
	case 0:			return 0;
	case EAGAIN:		return 11;
	case EINTR:		return 4;
	case ENOENT:		return 2;
	case EACCES:		return 13;
	case EPERM:		return 1;
	case ENOMEM:		return 12;
	case EINVAL:		return 22;
	case ENOBUFS:		return 105;
	case EMSGSIZE:		return 90;
	case ENODEV:		return 19;
	case EADDRNOTAVAIL:	return 99;
	case EAFNOSUPPORT:	return 97;
	case ENOTSUP:		return 95;
	case EBUSY:		return 16;
	case EPIPE:		return 32;
    case ETIMEDOUT:      return 110;
    case EEXIST:         return 17;
    case ESRCH:          return 3;
    case EBADF:          return 9;
    case EADDRINUSE:     return 98;
    case ENETUNREACH:    return 101;
    case EHOSTUNREACH:   return 113;
	}
	return 5;
}

static int
route_exec(const char *const argv[], char *out, size_t cap, void *unused)
{
    (void)unused;
    int rc = to_linux_errno(rtw_process_capture(argv, out, cap, 5000));
    return rtw_route_tool_status(argv, out, rc);
}

int
lkpi_host_netif_route_begin(const char *name, uint32_t ip, uint32_t dst, void **cookie)
{
    struct ifaddrs *all = NULL, *a;
    struct rtw_route_guard *g;
    int rc;
    if (!cookie) return 22;
    *cookie = NULL;
    if (!rtw_utun_name(name) || !if_nametoindex(name)) return 19;

    if (getifaddrs(&all)) return to_linux_errno(errno);
    for (a = all; a; a = a->ifa_next) {
        if (a->ifa_addr && a->ifa_addr->sa_family == AF_INET &&
            ((struct sockaddr_in *)a->ifa_addr)->sin_addr.s_addr == htonl(ip)) {
            freeifaddrs(all);
            return 98;
        }
    }
    freeifaddrs(all);
    g = calloc(1, sizeof(*g));
    if (!g) return 12;
    rc = rtw_route_prepare(g, name, ip, dst, route_exec, NULL);
    if (rc) { free(g); return rc; }
    *cookie = g;
    return 0;
}
/*
 * awdl0's address is rotated by the family after the driver created it, and nothing tells the driver (see
 * awdl_eng_set_mac): the interface itself is the one place that always holds the current one.
 */
int lkpi_host_netif_lladdr(const char *name, uint8_t mac[6])
{
    struct ifaddrs *all, *a;
    int rc = 19;

    if (!name || !mac) return 22;
    if (getifaddrs(&all)) return to_linux_errno(errno);
    for (a = all; a; a = a->ifa_next) {
        const struct sockaddr_dl *dl = (const struct sockaddr_dl *)a->ifa_addr;

        if (!a->ifa_name || strcmp(a->ifa_name, name) != 0 || !dl || dl->sdl_family != AF_LINK || dl->sdl_alen != 6)
            continue;
        memcpy(mac, LLADDR(dl), 6);
        rc = 0;
        break;
    }
    freeifaddrs(all);
    return rc;
}

int lkpi_host_netif_route_apply(void *cookie)
{
    return rtw_route_apply((struct rtw_route_guard *)cookie);
}
int lkpi_host_netif_route_end(void *cookie)
{
    int rc;
    if (!cookie) return 22;
    rc = rtw_route_finish((struct rtw_route_guard *)cookie);
    free(cookie);
    return rc;
}

static void
quad(uint32_t v, char *b, size_t n)
{
	snprintf(b, n, "%u.%u.%u.%u", (v >> 24) & 0xff, (v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff);
}

int
lkpi_host_netif_open(char *name, size_t namesz, int *fd)
{
	struct sockaddr_ctl sc;
	struct ctl_info info;
	socklen_t nl;
	int s, fl;

	if (name == NULL || namesz < IFNAMSIZ || fd == NULL)
		return 22;
	*fd = -1;
	memset(name, 0, namesz);
	if ((s = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL)) < 0)
		return to_linux_errno(errno);
	memset(&info, 0, sizeof(info));
	strncpy(info.ctl_name, UTUN_CONTROL_NAME, sizeof(info.ctl_name) - 1);
	if (ioctl(s, CTLIOCGINFO, &info) < 0) {
		int e = errno;

		close(s);
		return to_linux_errno(e);
	}
	memset(&sc, 0, sizeof(sc));
	sc.sc_len = sizeof(sc);
	sc.sc_family = AF_SYSTEM;
	sc.ss_sysaddr = AF_SYS_CONTROL;
	sc.sc_id = info.ctl_id;

	sc.sc_unit = 0;
	if (connect(s, (struct sockaddr *)&sc, sizeof(sc)) < 0) {
		int e = errno;

		close(s);
		return to_linux_errno(e);
	}
	nl = (socklen_t)namesz;
	int name_rc = getsockopt(s, SYSPROTO_CONTROL, UTUN_OPT_IFNAME, name, &nl);
    name[namesz-1] = '\0';
    if (name_rc < 0 || nl > namesz || !rtw_utun_name(name)) {
		int e = name_rc < 0 ? errno : ENODEV;

		close(s);

		return e != 0 ? to_linux_errno(e) : 19;
	}
	if ((fl = fcntl(s, F_GETFL, 0)) < 0 || fcntl(s, F_SETFL, fl | O_NONBLOCK) < 0 ||
        fcntl(s, F_SETFD, FD_CLOEXEC) < 0) {
        int e = errno; close(s); return to_linux_errno(e);
    }
	*fd = s;
	return 0;
}

int
lkpi_host_netif_config(const char *name, uint32_t ip, uint32_t mask, unsigned mtu)
{
    char a[24], mt[16], output[1024];
    const char *argv[] = { "/sbin/ifconfig", name, "inet", a, a,
        "netmask", "255.255.255.255", "mtu", mt, "up", NULL };
    if (!rtw_utun_name(name) || !rtw_unicast4(ip) || mask != 0xffffffffu || mtu != 1500)
        return 22;
    quad(ip, a, sizeof(a));
    snprintf(mt, sizeof(mt), "%u", mtu);
    return to_linux_errno(rtw_process_capture(argv, output, sizeof(output), 5000));
}

int
lkpi_host_netif_read(int fd, uint8_t *buf, size_t cap, size_t *len)
{
	uint32_t af = 0;
    struct msghdr msg;
	struct iovec iov[2];
	ssize_t n;

	if (fd < 0 || buf == NULL || len == NULL || cap == 0)
		return 22;
	*len = 0;
	iov[0].iov_base = &af;
	iov[0].iov_len = sizeof(af);
	iov[1].iov_base = buf;
	iov[1].iov_len = cap;
	memset(&msg, 0, sizeof(msg));
    msg.msg_iov = iov; msg.msg_iovlen = 2;
    n = recvmsg(fd, &msg, 0);
	if (n < 0)
		return to_linux_errno(errno);
	if ((msg.msg_flags & MSG_TRUNC) || n <= (ssize_t)sizeof(af))
        return 90;
	if (ntohl(af) != AF_INET)
		return 97;
	*len = (size_t)n - sizeof(af);
	return 0;
}

int
lkpi_host_netif_write(int fd, const uint8_t *ip, size_t len)
{
	uint32_t af = htonl(AF_INET);
	struct iovec iov[2];
	ssize_t n;

	if (fd < 0 || ip == NULL || len == 0)
		return 22;
	iov[0].iov_base = &af;
	iov[0].iov_len = sizeof(af);
	iov[1].iov_base = (void *)(uintptr_t)ip;
	iov[1].iov_len = len;
	n = writev(fd, iov, 2);
	if (n < 0)
		return to_linux_errno(errno);
	if ((size_t)n != len + sizeof(af))
		return 90;
	return 0;
}

void
lkpi_host_netif_close(int fd)
{
	if (fd >= 0)
		close(fd);
}

int
lkpi_host_netif_ping_start(const char *name, uint32_t src, uint32_t dst, unsigned count,
    const char *out, int *pid)
{
    char d[24], a[24], c[16];
    const char *argv[] = { "/sbin/ping", "-n", "-b", name, "-S", a, "-c", c,
        "-W", "1000", "-q", d, NULL };
    pid_t child;
    int rc, fd;
    if (!pid) return 22;
    *pid = -1;
    if (!rtw_utun_name(name) || !out || !rtw_unicast4(src) || !rtw_unicast4(dst) ||
        src == dst || !count || count > 32) return 22;
    quad(src, a, sizeof(a)); quad(dst, d, sizeof(d));
    snprintf(c, sizeof(c), "%u", count);

    fd = open(out, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return to_linux_errno(errno);
    rc = rtw_process_spawn(argv, fd, &child);
    close(fd);
    if (rc) return to_linux_errno(rc);
    *pid = (int)child;
    return 0;
}

int
lkpi_host_netif_ping_reap(int pid, const char *out, unsigned limit_ms, unsigned *sent, unsigned *recvd)
{
    int rc, fd, status = 0;
    FILE *f;
    struct stat st;
    char buf[4096];
    size_t n;
    if (pid <= 0 || !out || !sent || !recvd) return 22;
    *sent = *recvd = 0;
    rc = rtw_process_wait((pid_t)pid, limit_ms, &status);
    if (rc) return to_linux_errno(rc);
    if (!WIFEXITED(status) || (WEXITSTATUS(status) != 0 && WEXITSTATUS(status) != 2)) return 5;
    fd = open(out, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return to_linux_errno(errno);
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        (st.st_mode & 0777) != 0600 || st.st_nlink != 1) { close(fd); return 13; }
    f = fdopen(fd, "r");
    if (!f) { rc = errno; close(fd); return to_linux_errno(rc); }
    n = fread(buf, 1, sizeof(buf) - 1, f); buf[n] = 0;
    rc = ferror(f) || fgetc(f) != EOF ? 5 : 0;
    fclose(f);
    if (rc) return rc;
    rc = rtw_ping_summary(buf, sent, recvd);
    if (rc) return to_linux_errno(rc);
    if ((WEXITSTATUS(status) == 0) != (*recvd > 0)) { *sent = *recvd = 0; return 5; }
    return 0;
}

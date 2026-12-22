/* ASoC-lite overlay: the __kernel_* types of asm-generic/posix_types.h for 64-bit little-endian. Repeating an identical typedef is legal
 * C11, so this does not collide with a header that already has one. */
#ifndef NMX_ASOC_POSIX_TYPES_H
#define NMX_ASOC_POSIX_TYPES_H
typedef int __kernel_pid_t;
typedef int __kernel_ipc_pid_t;
typedef unsigned int __kernel_uid32_t;
typedef unsigned int __kernel_gid32_t;
typedef unsigned int __kernel_uid_t;
typedef unsigned int __kernel_gid_t;
typedef long __kernel_off_t;
typedef long long __kernel_loff_t;
typedef long __kernel_long_t;
typedef unsigned long __kernel_ulong_t;
typedef long __kernel_time_t;
typedef long long __kernel_time64_t;
typedef long __kernel_clock_t;
typedef int __kernel_timer_t;
typedef int __kernel_clockid_t;
typedef unsigned long __kernel_size_t;
typedef long __kernel_ssize_t;
typedef long __kernel_ptrdiff_t;
typedef unsigned int __kernel_mode_t;
typedef int __kernel_daddr_t;
typedef char *__kernel_caddr_t;
typedef unsigned short __kernel_old_uid_t;
#endif

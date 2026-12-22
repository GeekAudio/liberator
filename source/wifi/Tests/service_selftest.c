/*
 * service_selftest.c
 * RTW89 for macOS
 *
 * Host gate for the worker stop contract (Daemon/rt/host_service.c): a worker arms the stop handler before it touches
 * the chip, so a SIGTERM at any point ends in the normal teardown instead of killing the process with the chip's DMA
 * still running. Built twice by Tests/run.sh: the real service must pass every arm, LKPI_MUTANT_REARM_CLEARS must fail.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

int lkpi_host_service_arm(void);
int lkpi_host_service_stop(void);

static int pass, fail;

static void arm(const char *name, int ok)
{
	printf("  %s  %s\n", ok ? "ok  " : "FAIL", name);
	if (ok)
		pass++;
	else
		fail++;
}

/* Runs one scenario in a fresh child (the service keeps per-process state); returns the child's exit status, or 100 +
 * the signal number when the child was killed. */
static int scenario(int which)
{
	pid_t p = fork();
	if (p == 0) {
		if (which == 0) {          /* worker armed at its start, stopped before the link exists */
			if (lkpi_host_service_arm() != 0) _exit(2);
			raise(SIGTERM);
			_exit(lkpi_host_service_stop() ? 0 : 1);
		}
		if (which == 1) {          /* the link loop arms again after the stop already arrived */
			if (lkpi_host_service_arm() != 0) _exit(2);
			raise(SIGTERM);
			lkpi_host_service_arm();
			_exit(lkpi_host_service_stop() ? 0 : 1);
		}
		if (which == 2) {          /* no stop requested: nothing reads as a stop */
			if (lkpi_host_service_arm() != 0) _exit(2);
			lkpi_host_service_arm();
			_exit(lkpi_host_service_stop() ? 1 : 0);
		}
		_exit(3);
	}
	int st = 0;
	waitpid(p, &st, 0);
	return WIFSIGNALED(st) ? 100 + WTERMSIG(st) : WEXITSTATUS(st);
}

int main(void)
{
	int r;
	r = scenario(0); arm("a worker stopped before its link is up survives to run the teardown", r == 0);
	r = scenario(1); arm("arming again in the link loop keeps a stop that already arrived", r == 0);
	r = scenario(2); arm("arming twice with no stop requested reads no stop", r == 0);
	printf("service: %d passed, %d failed\n", pass, fail);
	return fail ? 1 : 0;
}

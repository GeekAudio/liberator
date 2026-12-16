/*
 * host_service.c
 * RTW89 for macOS
 *
 * Cooperative shutdown and supervisor-death detection.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/host.h>
#include <signal.h>
#include <unistd.h>
static volatile sig_atomic_t requested;
static pid_t parent;
static int armed;
static volatile sig_atomic_t soft;
static void request_stop(int sig) { if (sig == SIGUSR1) soft=1; else requested=1; }
/* Armed once per process, as the first thing a worker does. A stop request that arrives before the chip is up must still
 * end in the normal teardown (which turns the chip's DMA off): a worker killed by the default SIGTERM action leaves the
 * chip writing to ring memory that the next worker's probe no longer owns. A later call (the link loop arms too) keeps
 * a request that is already pending. */
int lkpi_host_service_arm(void)
{
    struct sigaction a={0};
#ifndef LKPI_MUTANT_REARM_CLEARS   /* the gate's mutant: every arm clears, as before */
    if (armed) return 0;
#endif
    requested=0;
    parent=getppid();
    if (parent<=1) return 32;
    a.sa_handler=request_stop; sigemptyset(&a.sa_mask);
    if(sigaction(SIGINT,&a,NULL)||sigaction(SIGTERM,&a,NULL)||sigaction(SIGUSR1,&a,NULL)) return 5;
    armed=1;
    return 0;
}
int lkpi_host_service_stop(void)
{ return requested || soft || (parent>0 && getppid()!=parent); }
/* A resident worker ends its current link on SIGUSR1 and goes on serving; SIGTERM, SIGINT or the supervisor's death
 * end the worker itself. */
int lkpi_host_service_hard_stop(void)
{ return requested || (parent>0 && getppid()!=parent); }
void lkpi_host_service_clear_soft(void) { soft=0; }

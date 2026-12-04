/*
 * suspend.h
 * RTW89 for macOS
 *
 * The PM notifier events (PM_HIBERNATION_PREPARE .. PM_POST_RESTORE) and register_pm_notifier / unregister_pm_notifier, as the Wi-Fi
 * drivers use them for suspend handling. Registration is declared here and defined by the runtime that needs it.
 *
 * Written for this port from the public API; no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef NMX_SUSPEND_H
#define NMX_SUSPEND_H
#include <linux/notifier.h>
#define PM_HIBERNATION_PREPARE	0x0001
#define PM_POST_HIBERNATION	0x0002
#define PM_SUSPEND_PREPARE	0x0003
#define PM_POST_SUSPEND		0x0004
#define PM_RESTORE_PREPARE	0x0005
#define PM_POST_RESTORE		0x0006
int register_pm_notifier(struct notifier_block *nb);
int unregister_pm_notifier(struct notifier_block *nb);
#endif

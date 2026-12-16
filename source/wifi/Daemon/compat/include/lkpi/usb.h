/*
 * usb.h
 * RTW89 for macOS
 *
 * Opaque USB types for <linux/usb.h>. There is NO USB stack behind them: the MediaTek mt76 headers name USB types for their USB
 * variants, and the PCIe parts (mt7921e, mt7925e) never use them. Declaring them lets mt76.h compile; a driver that tried to use
 * one would fail to link, which is the intended loud failure. Only the fields mt76.h's inline helpers read exist.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_USB_H
#define LKPI_USB_H

#include <lkpi/types.h>

struct device;

struct usb_device { struct device *dev_unused; };
struct usb_interface { struct device *dev_unused; };
struct usb_anchor { int unused; };
struct urb {
	int status;
	void *context;
	struct usb_anchor *anchor;
};

#define to_usb_interface(d)       ((struct usb_interface *)(void *)(d))
#define interface_to_usbdev(intf) ((struct usb_device *)(void *)(intf))
#define usb_sndbulkpipe(dev, ep)  ((unsigned int)(ep))
#define usb_rcvbulkpipe(dev, ep)  ((unsigned int)(ep))
int usb_bulk_msg(struct usb_device *dev, unsigned int pipe, void *data, int len, int *actual_len, int timeout);

#endif

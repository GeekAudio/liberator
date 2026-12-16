/*
 * usb_opaque_check.c
 * RTW89 for macOS
 *
 * Compile-only gate for lkpi/usb.h: the USB inline helpers of mt76.h (v6.14, copied unchanged) must compile against the opaque USB
 * types, and ESHUTDOWN must exist. Nothing is linked: there is no USB stack. run.sh builds it a second time with -DNO_USB_HEADER,
 * which pre-defines the header's include guard so the types vanish; that build must FAIL (the control that shows the check can see
 * the missing types).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifdef NO_USB_HEADER
#define LKPI_USB_H
#endif
#include <lkpi/lkpi.h>

struct mt76_usb_stub { unsigned char in_ep[4], out_ep[4]; };
struct mt76_dev_stub { struct device *dev; struct mt76_usb_stub usb; };

static inline bool
mt76u_urb_error(struct urb *urb)
{
	return urb->status &&
	       urb->status != -ECONNRESET &&
	       urb->status != -ESHUTDOWN &&
	       urb->status != -ENOENT;
}

static inline int
mt76u_bulk_msg(struct mt76_dev_stub *dev, void *data, int len, int *actual_len, int timeout, int ep)
{
	struct usb_interface *uintf = to_usb_interface(dev->dev);
	struct usb_device *udev = interface_to_usbdev(uintf);
	struct mt76_usb_stub *usb = &dev->usb;
	unsigned int pipe;

	if (actual_len)
		pipe = usb_rcvbulkpipe(udev, usb->in_ep[ep]);
	else
		pipe = usb_sndbulkpipe(udev, usb->out_ep[ep]);

	return usb_bulk_msg(udev, pipe, data, len, actual_len, timeout);
}

_Static_assert(ESHUTDOWN == 108, "Linux errno");
int usb_opaque_use(struct mt76_dev_stub *d, struct urb *u, struct usb_anchor *a)
{
	(void)a;
	return mt76u_urb_error(u) + mt76u_bulk_msg(d, 0, 0, 0, 0, 0);
}

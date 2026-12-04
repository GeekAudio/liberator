/* ASoC-lite overlay: Linux 7.x include/linux/device/faux.h (a device with no bus: soc-utils.c makes one for the dummy codec). LinuxKPI has no such
 * header. The type and the ops are real; faux_device_create/destroy are only declared (the link census reports them). */
#ifndef NMX_FAUX_H
#define NMX_FAUX_H
#include <linux/device.h>
struct faux_device { struct device dev; };
#define to_faux_device(x) container_of((x), struct faux_device, dev)
struct faux_device_ops {
	int (*probe)(struct faux_device *faux_dev);
	void (*remove)(struct faux_device *faux_dev);
};
struct faux_device *faux_device_create(const char *name, struct device *parent, const struct faux_device_ops *faux_ops);
struct faux_device *faux_device_create_with_groups(const char *name, struct device *parent, const struct faux_device_ops *faux_ops, const struct attribute_group **groups);
void faux_device_destroy(struct faux_device *faux_dev);
static inline void *faux_device_get_drvdata(const struct faux_device *faux_dev) { return dev_get_drvdata(&faux_dev->dev); }
static inline void faux_device_set_drvdata(struct faux_device *faux_dev, void *data) { dev_set_drvdata(&faux_dev->dev, data); }
#endif

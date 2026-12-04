/* ASoC-lite overlay: the auxiliary bus types and calls sound/soc/sof's client devices use (census: types and declarations only, no bus
 * behind them). Written here; Linux's header also carries sysfs bookkeeping nothing in SOF touches. */
#ifndef NMX_ASOC_AUXILIARY_BUS_H
#define NMX_ASOC_AUXILIARY_BUS_H
#include <linux/device.h>
#include <linux/pm.h>

#define AUXILIARY_NAME_SIZE 32
#define AUXILIARY_MODULE_PREFIX "auxiliary"

struct module;

struct auxiliary_device_id {
	char name[AUXILIARY_NAME_SIZE];
	unsigned long driver_data;
};

struct auxiliary_device {
	struct device dev;
	const char *name;
	unsigned int id;
};

struct auxiliary_driver {
	int (*probe)(struct auxiliary_device *auxdev, const struct auxiliary_device_id *id);
	void (*remove)(struct auxiliary_device *auxdev);
	void (*shutdown)(struct auxiliary_device *auxdev);
	int (*suspend)(struct auxiliary_device *auxdev, pm_message_t state);
	int (*resume)(struct auxiliary_device *auxdev);
	const char *name;
	struct device_driver driver;
	const struct auxiliary_device_id *id_table;
};

static inline void *auxiliary_get_drvdata(struct auxiliary_device *auxdev) { return dev_get_drvdata(&auxdev->dev); }
static inline void auxiliary_set_drvdata(struct auxiliary_device *auxdev, void *data) { dev_set_drvdata(&auxdev->dev, data); }
#define to_auxiliary_dev(d) container_of((d), struct auxiliary_device, dev)
#define to_auxiliary_drv(_drv) container_of((_drv), struct auxiliary_driver, driver)

int auxiliary_device_init(struct auxiliary_device *auxdev);
int __auxiliary_device_add(struct auxiliary_device *auxdev, const char *modname);
#define auxiliary_device_add(auxdev) __auxiliary_device_add((auxdev), "nmx")
void auxiliary_device_delete(struct auxiliary_device *auxdev);
void auxiliary_device_uninit(struct auxiliary_device *auxdev);
int __auxiliary_driver_register(struct auxiliary_driver *auxdrv, struct module *owner, const char *modname);
#define auxiliary_driver_register(auxdrv) __auxiliary_driver_register((auxdrv), 0, "nmx")
void auxiliary_driver_unregister(struct auxiliary_driver *auxdrv);
#endif

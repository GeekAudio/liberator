/*
 * misc.h
 * RTW89 for macOS
 *
 * The small kernel services rtw89 touches: ACPI (types + !CONFIG_ACPI behaviour), GUIDs, DMI quirks,.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_MISC_H
#define LKPI_MISC_H
#include <lkpi/types.h>
#include <lkpi/bits.h>
#include <lkpi/mem.h>

typedef struct { u8 b[16]; } guid_t;
typedef struct { u8 b[16]; } uuid_t;

#define GUID_INIT(a, b, c, d0, d1, d2, d3, d4, d5, d6, d7) ((guid_t){{ \
	(a) & 0xff, ((a) >> 8) & 0xff, ((a) >> 16) & 0xff, ((a) >> 24) & 0xff, \
	(b) & 0xff, ((b) >> 8) & 0xff, (c) & 0xff, ((c) >> 8) & 0xff, \
	(d0), (d1), (d2), (d3), (d4), (d5), (d6), (d7) }})
static inline bool guid_equal(const guid_t *a, const guid_t *b) { return memcmp(a, b, sizeof(*a)) == 0; }

typedef void *acpi_handle;
typedef u32 acpi_status;
typedef u32 acpi_object_type;
typedef u64 acpi_size;
typedef char *acpi_string;
#define AE_OK ((acpi_status)0x0000)
#define AE_NOT_FOUND ((acpi_status)0x0005)
#define AE_NOT_EXIST ((acpi_status)0x0006)
#define ACPI_SUCCESS(s) ((s) == AE_OK)
#define ACPI_FAILURE(s) ((s) != AE_OK)
#define ACPI_TYPE_ANY 0x00
#define ACPI_TYPE_INTEGER 0x01
#define ACPI_TYPE_STRING 0x02
#define ACPI_TYPE_BUFFER 0x03
#define ACPI_TYPE_PACKAGE 0x04
#define ACPI_ALLOCATE_BUFFER ((acpi_size)-1)
union acpi_object {
	acpi_object_type type;
	struct { acpi_object_type type; u64 value; } integer;
	struct { acpi_object_type type; u32 length; char *pointer; } string;
	struct { acpi_object_type type; u32 length; u8 *pointer; } buffer;
	struct { acpi_object_type type; u32 count; union acpi_object *elements; } package;
};
struct acpi_buffer { acpi_size length; void *pointer; };
struct acpi_object_list { u32 count; union acpi_object *pointer; };
#define ACPI_FREE(p) kfree(p)
#define ACPI_HANDLE(dev) ((acpi_handle)NULL)
static inline acpi_status acpi_get_handle(acpi_handle parent, acpi_string path, acpi_handle *ret)
{ (void)parent; (void)path; *ret = NULL; return AE_NOT_FOUND; }
static inline acpi_status acpi_evaluate_object(acpi_handle h, acpi_string path, struct acpi_object_list *args,
					       struct acpi_buffer *ret)
{ (void)h; (void)path; (void)args; (void)ret; return AE_NOT_FOUND; }
static inline union acpi_object *acpi_evaluate_dsm(acpi_handle h, const guid_t *guid, u64 rev, u64 func,
						   union acpi_object *argv4)
{ (void)h; (void)guid; (void)rev; (void)func; (void)argv4; return NULL; }
static inline bool acpi_check_dsm(acpi_handle h, const guid_t *guid, u64 rev, u64 funcs)
{ (void)h; (void)guid; (void)rev; (void)funcs; return false; }
#define has_acpi_companion(dev) false

enum dmi_field {
	DMI_NONE, DMI_BIOS_VENDOR, DMI_BIOS_VERSION, DMI_BIOS_DATE, DMI_BIOS_RELEASE, DMI_EC_FIRMWARE_RELEASE,
	DMI_SYS_VENDOR, DMI_PRODUCT_NAME, DMI_PRODUCT_VERSION, DMI_PRODUCT_SERIAL, DMI_PRODUCT_UUID, DMI_PRODUCT_SKU,
	DMI_PRODUCT_FAMILY, DMI_BOARD_VENDOR, DMI_BOARD_NAME, DMI_BOARD_VERSION, DMI_BOARD_SERIAL, DMI_BOARD_ASSET_TAG,
	DMI_CHASSIS_VENDOR, DMI_CHASSIS_TYPE, DMI_CHASSIS_VERSION, DMI_CHASSIS_SERIAL, DMI_CHASSIS_ASSET_TAG,
	DMI_STRING_MAX, DMI_OEM_STRING,
};
struct dmi_strmatch {
	unsigned char slot : 7;
	unsigned char exact_match : 1;
	char substr[79];
};
struct dmi_system_id {
	int (*callback)(const struct dmi_system_id *);
	const char *ident;
	struct dmi_strmatch matches[4];
	void *driver_data;
};
#define DMI_MATCH(a, b) { .slot = (a), .substr = (b) }
#define DMI_EXACT_MATCH(a, b) { .slot = (a), .exact_match = 1, .substr = (b) }

const struct dmi_system_id *dmi_first_match(const struct dmi_system_id *list);
int dmi_check_system(const struct dmi_system_id *list);
const char *dmi_get_system_info(int field);

enum led_brightness { LED_OFF = 0, LED_ON = 1, LED_HALF = 127, LED_FULL = 255 };
struct led_classdev {
	const char *name;
	unsigned int brightness;
	unsigned int max_brightness;
	int flags;
	void (*brightness_set)(struct led_classdev *cdev, enum led_brightness b);
	int (*blink_set)(struct led_classdev *cdev, unsigned long *delay_on, unsigned long *delay_off);
	int (*brightness_set_blocking)(struct led_classdev *cdev, enum led_brightness b);
	const char *default_trigger;
};
/* there is no LED class in the daemon: registering succeeds and does nothing */
static inline int led_classdev_register(struct device *parent, struct led_classdev *led) { (void)parent; (void)led; return 0; }
static inline void led_classdev_unregister(struct led_classdev *led) { (void)led; }
static inline int devm_led_classdev_register(struct device *parent, struct led_classdev *led) { (void)parent; (void)led; return 0; }
struct mc_subled {
	unsigned int color_index;
	unsigned int brightness;
	unsigned int intensity;
	unsigned int channel;
};
struct led_classdev_mc {
	struct led_classdev led_cdev;
	unsigned int num_colors;
	struct mc_subled *subled_info;
};
#define lcdev_to_mccdev(c) container_of((c), struct led_classdev_mc, led_cdev)

#define DECLARE_EWMA(name, _precision, _weight_rcp) \
	struct ewma_##name { unsigned long internal; }; \
	static inline void ewma_##name##_init(struct ewma_##name *e) \
	{ \
		BUILD_BUG_ON(!__builtin_constant_p(_precision)); \
		BUILD_BUG_ON(!__builtin_constant_p(_weight_rcp)); \
		BUILD_BUG_ON((_precision) > 30); \
		BUILD_BUG_ON((_weight_rcp) == 0 || ((_weight_rcp) & ((_weight_rcp) - 1))); \
		e->internal = 0; \
	} \
	static inline unsigned long ewma_##name##_read(struct ewma_##name *e) \
	{ return e->internal >> (_precision); } \
	static inline void ewma_##name##_add(struct ewma_##name *e, unsigned long val) \
	{ \
		unsigned long internal = READ_ONCE(e->internal); \
		unsigned long shift = (unsigned long)__builtin_ctzl((unsigned long)(_weight_rcp)); \
		WRITE_ONCE(e->internal, internal ? \
			(((internal << shift) - internal) + (val << (_precision))) >> shift : \
			(val << (_precision))); \
	}

typedef int (*cmp_func_t)(const void *a, const void *b);
typedef void (*swap_func_t)(void *a, void *b, int size);
void qsort(void *base, size_t nel, size_t width, int (*compar)(const void *, const void *));

static inline void sort(void *base, size_t num, size_t size, cmp_func_t cmp, swap_func_t swap)
{ (void)swap; qsort(base, num, size, cmp); }
u32 get_random_u32(void);
u16 get_random_u16(void);
u8 get_random_u8(void);
u64 get_random_u64(void);
void get_random_bytes(void *buf, size_t len);

u32 get_random_u32_below(u32 ceil);
#define prandom_u32_max get_random_u32_below

#endif

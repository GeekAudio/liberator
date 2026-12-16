/*
 * debugfs.h
 * RTW89 for macOS
 *
 * debugfs has no file system in the daemon: the blob wrapper type exists so drivers compile, and creating a file does nothing.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_DEBUGFS_H
#define LKPI_DEBUGFS_H
struct dentry;
struct debugfs_blob_wrapper {
	void *data;
	unsigned long size;
};
static inline struct dentry *lkpi_debugfs_create_blob(const char *name, unsigned short mode, struct dentry *parent,
						       struct debugfs_blob_wrapper *blob)
{
	(void)name; (void)mode; (void)parent; (void)blob;
	return NULL;
}
#define debugfs_create_blob(name, mode, parent, blob) lkpi_debugfs_create_blob((name), (mode), (parent), (blob))

/* debugfs has no file system here, so files and directories are never made; the types and calls exist so driver debugfs code
 * compiles and runs. A DEFINE_DEBUGFS_ATTRIBUTE / DEFINE_SHOW_ATTRIBUTE object keeps its callbacks so nothing reads as unused. */
struct seq_file;
struct inode { void *i_private; };
struct file { void *private_data; struct inode *f_inode; };
struct file_operations {
	void *owner;
	int (*open)(struct inode *, struct file *);
	long (*read)(struct file *, char *, unsigned long, long long *);
	long (*write)(struct file *, const char *, unsigned long, long long *);
	long long (*llseek)(struct file *, long long, int);
	int (*release)(struct inode *, struct file *);
	void *attr_get, *attr_set, *show;
	const char *attr_fmt;
};
#define DEFINE_DEBUGFS_ATTRIBUTE(__fops, __get, __set, __fmt) \
	static const struct file_operations __fops = { .attr_get = (void *)(__get), .attr_set = (void *)(__set), .attr_fmt = (__fmt) }
#define DEFINE_DEBUGFS_ATTRIBUTE_SIGNED(__fops, __get, __set, __fmt) DEFINE_DEBUGFS_ATTRIBUTE(__fops, __get, __set, __fmt)
#define DEFINE_SIMPLE_ATTRIBUTE(__fops, __get, __set, __fmt) DEFINE_DEBUGFS_ATTRIBUTE(__fops, __get, __set, __fmt)
#define DEFINE_SHOW_ATTRIBUTE(__name) static const struct file_operations __name##_fops = { .show = (void *)(__name##_show) }
static inline struct dentry *debugfs_create_dir(const char *name, struct dentry *parent) { (void)name; (void)parent; return NULL; }
static inline struct dentry *debugfs_create_file(const char *name, unsigned short mode, struct dentry *parent, void *data,
						  const struct file_operations *fops)
{
	(void)name; (void)mode; (void)parent; (void)data; (void)fops;
	return NULL;
}
#define debugfs_create_file_unsafe debugfs_create_file
#define debugfs_create_file_size(name, mode, parent, data, fops, size) debugfs_create_file((name), (mode), (parent), (data), (fops))
static inline void debugfs_remove(struct dentry *d) { (void)d; }
#define debugfs_remove_recursive debugfs_remove
static inline struct dentry *debugfs_create_devm_seqfile(struct device *dev, const char *name, struct dentry *parent,
							  int (*read_fn)(struct seq_file *s, void *data))
{
	(void)dev; (void)name; (void)parent; (void)read_fn;
	return NULL;
}
static inline int debugfs_file_get(struct dentry *d) { (void)d; return 0; }
static inline void debugfs_file_put(struct dentry *d) { (void)d; }
#define LKPI_DEBUGFS_VAR(fn, T) static inline void fn(const char *n, unsigned short m, struct dentry *p, T *v) { (void)n; (void)m; (void)p; (void)v; }
LKPI_DEBUGFS_VAR(debugfs_create_u8, unsigned char)
LKPI_DEBUGFS_VAR(debugfs_create_u16, unsigned short)
LKPI_DEBUGFS_VAR(debugfs_create_u32, unsigned int)
LKPI_DEBUGFS_VAR(debugfs_create_u64, unsigned long long)
LKPI_DEBUGFS_VAR(debugfs_create_x8, unsigned char)
LKPI_DEBUGFS_VAR(debugfs_create_x16, unsigned short)
LKPI_DEBUGFS_VAR(debugfs_create_x32, unsigned int)
LKPI_DEBUGFS_VAR(debugfs_create_bool, _Bool)
LKPI_DEBUGFS_VAR(debugfs_create_ulong, unsigned long)
#endif

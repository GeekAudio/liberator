/*
 * a2x_product.h - the properties of IODeviceTree:/product for the identity this machine presents.
 *
 * An Apple silicon Mac's firmware publishes a /product node. Daemons read it: apsd builds its ProductType from
 * "sub-product-type", and an outside tester saw it abort ("setObject:forKey: object cannot be nil (key: ProductType)")
 * with no properties on their route; on a real PC on 27.2 apsd ran fine without the node, so publishing it is a
 * precaution, not a measured fix. About This Mac takes the marketing name from "product-name". The set below is the part of a real
 * M1 Pro MacBook Pro's /product node that names the machine; the values follow the model the identity presents.
 * Pure C with no kernel headers, so tests/test_a2x_product.py compiles and runs it on the host.
 */
#ifndef A2X_PRODUCT_H
#define A2X_PRODUCT_H

#include <stddef.h>

#define A2X_PRODUCT_VAL 64
struct a2x_product_kv { const char *key; char val[A2X_PRODUCT_VAL]; };

/* The marketing name of a model. UNVERIFIED for Mac15,14: the year was taken from the desktop model's row of the identity
 * table, not read from an Apple dump. Other models keep the kind of Mac without a year, never an empty name. */
static inline const char *
a2x_product_marketing(const char *model)
{
	static const struct { const char *model, *name; } t[] = {
		{ "Mac15,14", "Mac Studio (2023)" },
		{ "Mac17,15", "Mac Studio" },
		{ "Mac17,3", "MacBook Air" },
		{ "Mac17,9", "MacBook Pro" },
	};
	for (size_t i = 0; model && i < sizeof t / sizeof t[0]; i++) {
		const char *a = model, *b = t[i].model;
		while (*a && *a == *b) { a++; b++; }
		if (!*a && !*b) return t[i].name;
	}
	return "Mac";
}

static inline size_t
a2x_product_copy(char *dst, const char *src)
{
	size_t n = 0;
	for (; src && src[n] && n < A2X_PRODUCT_VAL - 1; n++) dst[n] = src[n];
	dst[n] = 0;
	return n;
}

static inline int
a2x_product_printable(const char *s)
{
	size_t n = 0;
	for (; s && s[n]; n++)
		if ((unsigned char)s[n] < 0x20 || (unsigned char)s[n] > 0x7e) return 0;
	return n > 0 && n < A2X_PRODUCT_VAL;
}

/* Fills out[] with the /product properties and returns how many; 0 when the model is not usable (then nothing is
 * published and the node stays as it was). board may be empty (unique-model is then left out); soc may be empty
 * (product-soc-name is then left out); name_override replaces the marketing name when it is plain text. */
#define A2X_PRODUCT_MAX 8
static inline int
a2x_product_props(const char *model, const char *board, const char *soc, const char *name_override,
    struct a2x_product_kv *out, int max)
{
	int n = 0;
	const char *name;

	if (!a2x_product_printable(model) || max < A2X_PRODUCT_MAX) return 0;
	name = (name_override && a2x_product_printable(name_override)) ? name_override : a2x_product_marketing(model);
#define KV(k, v) do { out[n].key = (k); a2x_product_copy(out[n].val, (v)); n++; } while (0)
	KV("name", "product");
	KV("product-name", name);
	KV("product-description", name);
	KV("sub-product-type", model);
	KV("fdr-product-type", model);
	KV("artwork-device-idiom", "mac");
	if (a2x_product_printable(soc)) KV("product-soc-name", soc);
	if (a2x_product_printable(board)) KV("unique-model", board);
#undef KV
	return n;
}

#endif

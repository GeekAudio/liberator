/*
 * host_crypto.c
 * RTW89 for macOS
 *
 * The four primitives the WPA2 supplicant needs, on the macOS side of the seam.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <CommonCrypto/CommonHMAC.h>
#include <CommonCrypto/CommonKeyDerivation.h>
#include <CommonCrypto/CommonCryptor.h>
#include <CommonCrypto/CommonSymmetricKeywrap.h>
#include <string.h>

#include <lkpi/host.h>

#define LK_EINVAL	22
#define LK_EIO		5
#define LK_EBADMSG	74

int32_t
lkpi_host_hmac_sha1(const uint8_t *key, unsigned keylen, const uint8_t *const *chunks, const unsigned *lens,
    unsigned n, uint8_t *mac)
{
	CCHmacContext ctx;
	unsigned i;

	if (key == NULL || mac == NULL || (n > 0 && (chunks == NULL || lens == NULL)))
		return LK_EINVAL;

	if (keylen == 0)
		return LK_EINVAL;
	CCHmacInit(&ctx, kCCHmacAlgSHA1, key, keylen);
	for (i = 0; i < n; i++) {
		if (lens[i] == 0)
			continue;
		if (chunks[i] == NULL) {
			memset(&ctx, 0, sizeof(ctx));
			return LK_EINVAL;
		}
		CCHmacUpdate(&ctx, chunks[i], lens[i]);
	}
	CCHmacFinal(&ctx, mac);
	memset(&ctx, 0, sizeof(ctx));
	return 0;
}

int32_t
lkpi_host_pbkdf2_sha1(const char *pass, unsigned passlen, const uint8_t *salt, unsigned saltlen, unsigned iters,
    uint8_t *out, unsigned outlen)
{
	int rc;

	if (pass == NULL || salt == NULL || out == NULL || outlen == 0 || iters == 0)
		return LK_EINVAL;

	if (passlen < 8 || passlen > 63 || saltlen == 0 || saltlen > 32)
		return LK_EINVAL;
	rc = CCKeyDerivationPBKDF(kCCPBKDF2, pass, passlen, salt, saltlen, kCCPRFHmacAlgSHA1, iters, out, outlen);
	if (rc != 0) {
		memset(out, 0, outlen);
		return LK_EIO;
	}
	return 0;
}

int32_t
lkpi_host_aes_unwrap(const uint8_t *kek, unsigned keklen, const uint8_t *in, unsigned inlen, uint8_t *out,
    unsigned outlen)
{
	size_t got = outlen;
	int rc;

	if (kek == NULL || in == NULL || out == NULL)
		return LK_EINVAL;
	if (keklen != 16 && keklen != 24 && keklen != 32)
		return LK_EINVAL;

	if (inlen < 24 || (inlen % 8) != 0 || outlen < inlen - 8)
		return LK_EINVAL;
	rc = CCSymmetricKeyUnwrap(kCCWRAPAES, CCrfc3394_iv, CCrfc3394_ivLen, kek, keklen, in, inlen, out, &got);
	if (rc != kCCSuccess || got != (size_t)(inlen - 8)) {
		memset(out, 0, outlen);

		return LK_EBADMSG;
	}
	return 0;
}

int32_t
lkpi_host_aes_wrap(const uint8_t *kek, unsigned keklen, const uint8_t *in, unsigned inlen, uint8_t *out,
    unsigned outlen)
{
	size_t got = outlen;
	int rc;

	if (kek == NULL || in == NULL || out == NULL)
		return LK_EINVAL;
	if (keklen != 16 && keklen != 24 && keklen != 32)
		return LK_EINVAL;
	if (inlen < 16 || (inlen % 8) != 0 || outlen < inlen + 8)
		return LK_EINVAL;
	rc = CCSymmetricKeyWrap(kCCWRAPAES, CCrfc3394_iv, CCrfc3394_ivLen, kek, keklen, in, inlen, out, &got);
	if (rc != kCCSuccess || got != (size_t)(inlen + 8)) {
		memset(out, 0, outlen);
		return LK_EIO;
	}
	return 0;
}

/* Signature and hash of update packages, with Mbed TLS. */
#include <string.h>

#include "mbedtls/base64.h"
#include "mbedtls/ecp.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"

#include "update.h"

void update_sha256(const unsigned char *data, size_t len, char out[65])
{
	static const char hex[] = "0123456789abcdef";
	unsigned char sum[32];

	mbedtls_sha256(data, len, sum, 0);
	for (int i = 0; i < 32; i++) {
		out[2 * i] = hex[sum[i] >> 4];
		out[2 * i + 1] = hex[sum[i] & 15];
	}
	out[64] = '\0';
}

int update_verify(const char *pubfile, const char *version, long size, const char *sha256, const char *sig_b64,
		  const char **why)
{
	mbedtls_pk_context pk;
	unsigned char sig[128], hash[48];
	char msg[256];
	size_t siglen = 0;
	int ok = -1;

	mbedtls_pk_init(&pk);
	if (mbedtls_pk_parse_public_keyfile(&pk, pubfile)) {
		*why = "no usable buddycam/update.pub on the card";
		goto out;
	}
	if (mbedtls_pk_get_type(&pk) != MBEDTLS_PK_ECKEY ||
	    mbedtls_ecp_keypair_get_group_id(mbedtls_pk_ec(pk)) != MBEDTLS_ECP_DP_SECP384R1) {
		*why = "buddycam/update.pub is not an ECDSA P-384 key";
		goto out;
	}
	if (mbedtls_base64_decode(sig, sizeof(sig), &siglen, (const unsigned char *)sig_b64, strlen(sig_b64)) ||
	    siglen == 0) {
		*why = "the signature is not base64";
		goto out;
	}
	if (update_message(msg, sizeof(msg), version, size, sha256) < 0) {
		*why = "the offer is too long";
		goto out;
	}
	mbedtls_sha512((const unsigned char *)msg, strlen(msg), hash, 1 /* SHA-384 */);
	if (mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA384, hash, sizeof(hash), sig, siglen)) {
		*why = "the signature does not match buddycam/update.pub";
		goto out;
	}
	ok = 0;
out:
	mbedtls_pk_free(&pk);
	return ok;
}

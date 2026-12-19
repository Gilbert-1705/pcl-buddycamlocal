#include "tls.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

#include "log.h"

struct tls {
	mbedtls_net_context net;
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config conf;
	mbedtls_ctr_drbg_context drbg;
	mbedtls_entropy_context entropy;
	mbedtls_x509_crt ca;
};

static const int suites[] = {
	MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
	MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
	MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
	MBEDTLS_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
	MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384,
	MBEDTLS_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
	0,
};

void tls_fingerprint(const unsigned char *der, size_t len, char out[65])
{
	static const char hex[] = "0123456789abcdef";
	unsigned char sum[32];

	mbedtls_sha256(der, len, sum, 0);
	for (int i = 0; i < 32; i++) {
		out[2 * i] = hex[sum[i] >> 4];
		out[2 * i + 1] = hex[sum[i] & 15];
	}
	out[64] = '\0';
}

int tls_pin_equal(const char *a, const char *b)
{
	unsigned diff = 0;

	if (strlen(a) != 64 || strlen(b) != 64)
		return 0;
	for (int i = 0; i < 64; i++)
		diff |= (unsigned)(tolower((unsigned char)a[i]) ^ tolower((unsigned char)b[i]));
	return diff == 0;
}

static void why(const char *what, int ret)
{
	char buf[96];

	mbedtls_strerror(ret, buf, sizeof(buf));
	ERR("pcl: %s: %s (-0x%04x)", what, buf, (unsigned)-ret);
}

void tls_close(struct tls *t)
{
	if (!t)
		return;
	mbedtls_ssl_close_notify(&t->ssl);
	mbedtls_net_free(&t->net);
	mbedtls_ssl_free(&t->ssl);
	mbedtls_ssl_config_free(&t->conf);
	mbedtls_x509_crt_free(&t->ca);
	mbedtls_ctr_drbg_free(&t->drbg);
	mbedtls_entropy_free(&t->entropy);
	free(t);
}

struct tls *tls_open(const char *host, const char *port, const char *pin, const char *ca_file, int timeout_ms)
{
	struct tls *t = calloc(1, sizeof(*t));
	int ret;

	if (!t)
		return NULL;
	mbedtls_net_init(&t->net);
	mbedtls_ssl_init(&t->ssl);
	mbedtls_ssl_config_init(&t->conf);
	mbedtls_x509_crt_init(&t->ca);
	mbedtls_ctr_drbg_init(&t->drbg);
	mbedtls_entropy_init(&t->entropy);

	if ((ret = mbedtls_ctr_drbg_seed(&t->drbg, mbedtls_entropy_func, &t->entropy,
					 (const unsigned char *)"bcl-camd", 8))) {
		why("random", ret);
		goto fail;
	}
	if (!pin[0]) {
		if ((ret = mbedtls_x509_crt_parse_file(&t->ca, ca_file))) {
			why("CA file (no pcl_pin either)", ret);
			goto fail;
		}
	}
	if ((ret = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
					       MBEDTLS_SSL_PRESET_DEFAULT))) {
		why("TLS setup", ret);
		goto fail;
	}
	mbedtls_ssl_conf_min_tls_version(&t->conf, MBEDTLS_SSL_VERSION_TLS1_2);
	mbedtls_ssl_conf_max_tls_version(&t->conf, MBEDTLS_SSL_VERSION_TLS1_2);
	mbedtls_ssl_conf_ciphersuites(&t->conf, suites);
	mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random, &t->drbg);
	mbedtls_ssl_conf_read_timeout(&t->conf, (uint32_t)timeout_ms);
	if (pin[0]) {
		/* The pin decides, after the handshake and before any byte is sent. */
		mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_OPTIONAL);
	} else {
		mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
		mbedtls_ssl_conf_ca_chain(&t->conf, &t->ca, NULL);
	}
	if ((ret = mbedtls_ssl_setup(&t->ssl, &t->conf)) || (ret = mbedtls_ssl_set_hostname(&t->ssl, host))) {
		why("TLS setup", ret);
		goto fail;
	}

	if ((ret = mbedtls_net_connect(&t->net, host, port, MBEDTLS_NET_PROTO_TCP))) {
		why("connect", ret);
		goto fail;
	}
	{
		/* sends must not hang either */
		struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
		setsockopt(t->net.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	}
	mbedtls_ssl_set_bio(&t->ssl, &t->net, mbedtls_net_send, NULL, mbedtls_net_recv_timeout);
	while ((ret = mbedtls_ssl_handshake(&t->ssl))) {
		if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
			if (ret == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
				char flags[160];
				mbedtls_x509_crt_verify_info(flags, sizeof(flags), "", mbedtls_ssl_get_verify_result(&t->ssl));
				for (char *p = flags; *p; p++)
					if (*p == '\n')
						*p = ' ';
				ERR("pcl: server certificate refused by pcl-ca.pem:%s", flags);
			} else {
				why("TLS handshake", ret);
			}
			goto fail;
		}
	}

	if (pin[0]) {
		const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&t->ssl);
		char seen[65];

		if (!peer) {
			ERR("pcl: server sent no certificate");
			goto fail;
		}
		tls_fingerprint(peer->raw.p, peer->raw.len, seen);
		if (!tls_pin_equal(seen, pin)) {
			ERR("pcl: server certificate does not match pcl_pin; it has %s", seen);
			goto fail;
		}
	}
	return t;
fail:
	tls_close(t);
	return NULL;
}

int tls_write(struct tls *t, const void *buf, size_t len)
{
	const unsigned char *p = buf;

	while (len > 0) {
		int ret = mbedtls_ssl_write(&t->ssl, p, len);
		if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (ret <= 0) {
			why("send", ret);
			return -1;
		}
		p += ret;
		len -= (size_t)ret;
	}
	return 0;
}

long tls_read(struct tls *t, void *buf, size_t len)
{
	for (;;) {
		int ret = mbedtls_ssl_read(&t->ssl, buf, len);
		if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE)
			continue;
		if (ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || ret == 0)
			return 0;
		if (ret < 0) {
			why("receive", ret);
			return -1;
		}
		return ret;
	}
}

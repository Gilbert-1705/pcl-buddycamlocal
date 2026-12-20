/* The parts of updates without crypto or files: version order and the
 * payload's file list. Mirrors checkPayload in extension/internal/cam/update.go. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "update.h"

static int parse_version(const char *s, long v[3])
{
	for (int i = 0; i < 3; i++) {
		char *end;
		int digits = 0;

		for (const char *p = s; *p >= '0' && *p <= '9'; p++)
			digits++;
		if (digits < 1 || digits > 4)
			return -1;
		v[i] = strtol(s, &end, 10);
		if (i < 2 && *end != '.')
			return -1;
		if (i == 2 && *end != '\0')
			return -1;
		s = end + 1;
	}
	return 0;
}

int update_newer(const char *a, const char *b)
{
	long va[3], vb[3];

	if (parse_version(a, va) || parse_version(b, vb))
		return -1;
	for (int i = 0; i < 3; i++)
		if (va[i] != vb[i])
			return va[i] > vb[i];
	return 0;
}

static const struct {
	const char *name;
	const char *start;
	size_t start_len;
} files[] = {
	{ "camd", "\x7f" "ELF\x01\x01", 6 },
	{ "lp_app.sh", "#!/bin/sh\n", 10 },
	{ "VERSION", "", 0 },
};

int update_walk(const unsigned char *p, size_t len, const char *version,
		int (*fn)(const char *name, const unsigned char *data, size_t n, void *arg), void *arg,
		const char **why)
{
	int seen[3] = { 0, 0, 0 };

	while (len > 0) {
		const unsigned char *nl = memchr(p, '\n', len < 65 ? len : 65);
		char head[66], *sp, *end;
		long n;
		int f = -1;

		if (!nl) {
			*why = "a file header in the payload is broken";
			return -1;
		}
		memcpy(head, p, (size_t)(nl - p));
		head[nl - p] = '\0';
		sp = strchr(head, ' ');
		if (!sp) {
			*why = "a file header in the payload is broken";
			return -1;
		}
		*sp = '\0';
		n = strtol(sp + 1, &end, 10);
		size_t rest = len - (size_t)(nl - p) - 1;
		if (*end || end == sp + 1 || n < 1 || (size_t)n > rest) {
			*why = "a file size in the payload is wrong";
			return -1;
		}
		for (int i = 0; i < 3; i++)
			if (!strcmp(head, files[i].name))
				f = i;
		if (f < 0 || seen[f]) {
			*why = "the payload carries a file an update may not change, or one twice";
			return -1;
		}
		const unsigned char *data = nl + 1;
		if ((size_t)n < files[f].start_len || memcmp(data, files[f].start, files[f].start_len)) {
			*why = "a file in the payload does not look like what it is named";
			return -1;
		}
		if (f == 2) {
			char v[32];
			size_t k = (size_t)n < sizeof(v) - 1 ? (size_t)n : sizeof(v) - 1;
			memcpy(v, data, k);
			v[k] = '\0';
			v[strcspn(v, "\r\n \t")] = '\0';
			if (strcmp(v, version)) {
				*why = "VERSION in the payload differs from the offered version";
				return -1;
			}
		}
		if (fn && fn(files[f].name, data, (size_t)n, arg)) {
			*why = "a file could not be written";
			return -1;
		}
		seen[f] = 1;
		p = data + n;
		len = rest - (size_t)n;
	}
	if (!seen[0]) {
		*why = "the payload has no camd";
		return -1;
	}
	return 0;
}

int update_message(char *out, size_t cap, const char *version, long size, const char *sha256)
{
	int n = snprintf(out, cap, "pcl-buddycamlocal update v1\nversion=%s\nsize=%ld\nsha256=%s\n", version, size, sha256);

	return n > 0 && (size_t)n < cap ? n : -1;
}

#include "json.h"

#include <stdio.h>
#include <string.h>

#define JSMN_STATIC
#define JSMN_STRICT
#include "jsmn.h"

_Static_assert(sizeof(jsmntok_t) <= sizeof(jr_token), "jr_token too small");

void jw_init(struct jw *w, char *buf, size_t cap)
{
	w->buf = buf;
	w->cap = cap;
	w->len = 0;
	w->bad = cap == 0;
	w->first = 1;
	if (cap)
		buf[0] = '\0';
}

static void put(struct jw *w, const char *s, size_t n)
{
	if (w->bad || w->len + n + 1 > w->cap) {
		w->bad = 1;
		return;
	}
	memcpy(w->buf + w->len, s, n);
	w->len += n;
	w->buf[w->len] = '\0';
}

static void puts_(struct jw *w, const char *s) { put(w, s, strlen(s)); }

static void quoted(struct jw *w, const char *s, size_t n)
{
	static const char hex[] = "0123456789abcdef";

	put(w, "\"", 1);
	for (size_t i = 0; i < n; i++) {
		unsigned char c = (unsigned char)s[i];
		char esc[7];

		switch (c) {
		case '"': put(w, "\\\"", 2); break;
		case '\\': put(w, "\\\\", 2); break;
		case '\n': put(w, "\\n", 2); break;
		case '\r': put(w, "\\r", 2); break;
		case '\t': put(w, "\\t", 2); break;
		default:
			if (c < 0x20 || c == 0x7f) {
				esc[0] = '\\'; esc[1] = 'u'; esc[2] = '0'; esc[3] = '0';
				esc[4] = hex[c >> 4]; esc[5] = hex[c & 15]; esc[6] = 0;
				put(w, esc, 6);
			} else {
				put(w, (const char *)&s[i], 1);
			}
		}
	}
	put(w, "\"", 1);
}

void jw_open(struct jw *w) { put(w, "{", 1); w->first = 1; }
void jw_close(struct jw *w) { put(w, "}", 1); w->first = 0; }

void jw_key(struct jw *w, const char *k)
{
	if (!w->first)
		put(w, ",", 1);
	w->first = 0;
	quoted(w, k, strlen(k));
	put(w, ":", 1);
}

void jw_strn(struct jw *w, const char *k, const char *v, size_t n)
{
	jw_key(w, k);
	quoted(w, v, n);
}

void jw_str(struct jw *w, const char *k, const char *v) { jw_strn(w, k, v, strlen(v)); }

void jw_int(struct jw *w, const char *k, long long v)
{
	char num[24];

	jw_key(w, k);
	snprintf(num, sizeof(num), "%lld", v);
	puts_(w, num);
}

void jw_num1(struct jw *w, const char *k, double v)
{
	char num[32];

	jw_key(w, k);
	if (!(v >= -1e9 && v <= 1e9)) /* NaN and out of range */
		v = 0;
	snprintf(num, sizeof(num), "%.1f", v);
	puts_(w, num);
}

int jw_ok(const struct jw *w) { return !w->bad; }

/* ------------------------------------------------------------------ read */

#define T(r) ((const jsmntok_t *)(r)->tok)

int jr_parse(struct jr *r, jr_token *tokens, const char *js, size_t len)
{
	jsmn_parser p;

	jsmn_init(&p);
	r->js = js;
	r->tok = tokens;
	r->root = 0;
	r->n = jsmn_parse(&p, js, len, (jsmntok_t *)tokens, JR_MAX_TOKENS);
	if (r->n < 1 || T(r)[0].type != JSMN_OBJECT) {
		r->n = -1;
		return -1;
	}
	return 0;
}

/* Index just past token i and everything inside it. */
static int skip(const struct jr *r, int i)
{
	int left = 1;

	while (left > 0 && i < r->n) {
		if (T(r)[i].type == JSMN_OBJECT)
			left += T(r)[i].size * 2;
		else if (T(r)[i].type == JSMN_ARRAY)
			left += T(r)[i].size;
		left--;
		i++;
	}
	return i;
}

int jr_each(const struct jr *r, int (*fn)(const struct jr *, const char *, size_t, int, void *), void *arg)
{
	int i, members, rc;

	if (r->n < 1 || r->root < 0 || r->root >= r->n || T(r)[r->root].type != JSMN_OBJECT)
		return -1;
	members = T(r)[r->root].size;
	i = r->root + 1;
	for (int m = 0; m < members && i + 1 < r->n; m++) {
		const jsmntok_t *k = &T(r)[i];
		if (k->type != JSMN_STRING)
			return -1;
		if ((rc = fn(r, r->js + k->start, (size_t)(k->end - k->start), i + 1, arg)))
			return rc;
		i = skip(r, i + 1);
	}
	return 0;
}

struct find { const char *k; size_t n; int at; };

static int match(const struct jr *r, const char *key, size_t n, int value, void *arg)
{
	struct find *f = arg;

	(void)r;
	if (n == f->n && !memcmp(key, f->k, n)) {
		f->at = value;
		return 1;
	}
	return 0;
}

int jr_find(const struct jr *r, const char *k)
{
	struct find f = { k, strlen(k), -1 };

	jr_each(r, match, &f);
	return f.at;
}

int jr_enter(struct jr *r, const char *k)
{
	int at = jr_find(r, k);

	if (at < 0 || T(r)[at].type != JSMN_OBJECT)
		return -1;
	r->root = at;
	return 0;
}

int jr_long(const struct jr *r, int v, long long *out)
{
	long long x = 0;
	int neg = 0, digits = 0;

	if (v < 0 || v >= r->n || T(r)[v].type != JSMN_PRIMITIVE)
		return -1;
	const char *s = r->js + T(r)[v].start, *e = r->js + T(r)[v].end;
	if (s < e && *s == '-') {
		neg = 1;
		s++;
	}
	for (; s < e; s++, digits++) {
		if (*s < '0' || *s > '9' || digits >= 15)
			return -1;
		x = x * 10 + (*s - '0');
	}
	if (!digits)
		return -1;
	*out = neg ? -x : x;
	return 0;
}

int jr_true(const struct jr *r, int v)
{
	return v >= 0 && v < r->n && T(r)[v].type == JSMN_PRIMITIVE && T(r)[v].end - T(r)[v].start == 4 &&
	       !memcmp(r->js + T(r)[v].start, "true", 4);
}

static int hexval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

int jr_string(const struct jr *r, int v, char *out, size_t cap)
{
	size_t o = 0;

	if (v < 0 || v >= r->n || T(r)[v].type != JSMN_STRING || cap == 0)
		return -1;
	for (int i = T(r)[v].start; i < T(r)[v].end; i++) {
		char c = r->js[i];
		if (c == '\\') {
			if (++i >= T(r)[v].end)
				return -1;
			switch (r->js[i]) {
			case '"': c = '"'; break;
			case '\\': c = '\\'; break;
			case '/': c = '/'; break;
			case 'n': c = '\n'; break;
			case 'r': c = '\r'; break;
			case 't': c = '\t'; break;
			case 'b': c = '\b'; break;
			case 'f': c = '\f'; break;
			case 'u': {
				int x = 0;
				if (i + 4 >= T(r)[v].end)
					return -1;
				for (int k = 1; k <= 4; k++) {
					int h = hexval(r->js[i + k]);
					if (h < 0)
						return -1;
					x = x * 16 + h;
				}
				if (x == 0 || x >= 0x80) /* not needed by this protocol */
					return -1;
				c = (char)x;
				i += 4;
				break;
			}
			default:
				return -1;
			}
		}
		if (o + 1 >= cap)
			return -1;
		out[o++] = c;
	}
	out[o] = '\0';
	return 0;
}

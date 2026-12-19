/* Small JSON helpers for the Connect Local client.
 *
 * Writing: a bounded buffer that refuses to overflow (jw_ok() tells whether
 * everything fitted). Reading: jsmn tokens, looked up by key in the top-level
 * object or in one nested object. Only what device-api.md needs. */
#ifndef BCL_JSON_H
#define BCL_JSON_H

#include <stddef.h>

struct jw {
	char *buf;
	size_t cap, len;
	int bad;   /* something did not fit */
	int first; /* no member written yet in the current object */
};

void jw_init(struct jw *w, char *buf, size_t cap);
void jw_open(struct jw *w);              /* { */
void jw_close(struct jw *w);             /* } */
void jw_key(struct jw *w, const char *k);       /* "k": (opens a nested value) */
void jw_str(struct jw *w, const char *k, const char *v);
void jw_strn(struct jw *w, const char *k, const char *v, size_t n);
void jw_int(struct jw *w, const char *k, long long v);
void jw_num1(struct jw *w, const char *k, double v); /* one decimal */
int jw_ok(const struct jw *w);

#define JR_MAX_TOKENS 128

/* Room for one jsmn token (checked in json.c). */
typedef struct { int raw[4]; } jr_token;

struct jr {
	const char *js;
	int n;      /* tokens, or < 0 if the text was not JSON */
	int root;   /* index of the object being looked in */
	jr_token *tok;
};

/* Parse js (length len, need not be NUL-terminated). 0 if the top is an
 * object, -1 otherwise. */
int jr_parse(struct jr *r, jr_token *tokens, const char *js, size_t len);
/* Token index of key k's value in the object at r->root, or -1. */
int jr_find(const struct jr *r, const char *k);
/* Look inside the object under key k (r->root changes); -1 if none. */
int jr_enter(struct jr *r, const char *k);
/* For each member of the object at r->root: calls fn with key and value
 * index. Stops when fn returns non-zero. */
int jr_each(const struct jr *r, int (*fn)(const struct jr *r, const char *key, size_t keylen, int value, void *arg),
	    void *arg);
/* Value as a whole number; -1 if missing or not one. */
int jr_long(const struct jr *r, int value, long long *out);
/* Value as a string (unescaped, \u only below 0x80); -1 if missing, not a
 * string or longer than cap - 1. */
int jr_string(const struct jr *r, int value, char *out, size_t cap);
/* Value is true. */
int jr_true(const struct jr *r, int value);

#endif

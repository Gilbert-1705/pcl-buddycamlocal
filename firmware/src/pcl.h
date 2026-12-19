/* Client of the BuddyCam Local extension in Prusa Connect Local.
 *
 * The camera always calls; nothing listens for management. Every 10 s it
 * reports its status and takes, in the answer, new settings, a request for
 * its logs or a restart (docs/device-api.md). Without pcl_url nothing here
 * runs and remote.conf is ignored. */
#ifndef BCL_PCL_H
#define BCL_PCL_H

#include "config.h"

/* Exit codes the boot script acts on. */
#define PCL_EXIT_RESTART 3 /* start camd again at once */
#define PCL_EXIT_REBOOT 4  /* restart the camera */

/* The folder on the card for the camera's identity, remote.conf and logs. */
void pcl_set_dir(const char *dir);

/* Settings from the page, on top of camera.conf: remote.conf in the card
 * folder. Only the keys the page may change are taken; if the result does
 * not pass config_check, camera.conf alone is used. Call after config_load.
 * Returns the number of refused lines. */
int pcl_load_remote(struct config *c);

int pcl_start(void);
void pcl_stop(void);

/* 0, or PCL_EXIT_* once the page asked for a restart (camd then stops). */
int pcl_exit_code(void);

/* ---- parts tested on the host (tests/test_main.c) ---- */

/* Is this a key the page may set? */
int pcl_remote_key(const char *key);

/* Split https://host[:port][/] into host (no brackets) and port ("443"). */
int pcl_split_url(const char *url, char *host, size_t hostcap, char *port, size_t portcap);

/* An HTTP/1.1 response read to its end: status and body, chunked or not.
 * The body is moved to the start of buf and NUL-terminated. Returns the
 * status, or -1 if the response is not one. */
int pcl_parse_response(char *buf, size_t len, char **body, size_t *bodylen);

/* The settings object of an answer as remote.conf text. Values are checked
 * against card (camd's parser and config_check); refused keys go to
 * refused (comma-separated). keep_password is the still_password of the
 * remote.conf in use, kept when the answer has none. Returns 0 if out fits. */
struct jr;
int pcl_settings_text(const struct jr *answer, int rev, const struct config *card, const char *keep_password,
		      char *out, size_t cap, char *refused, size_t refcap);

#endif

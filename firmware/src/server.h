#ifndef BCL_SERVER_H
#define BCL_SERVER_H

int server_start(void);
void server_stop(void);
/* Pictures served since start. */
unsigned long long server_pictures(void);

#endif

/*
 * protocol.h - the client/server protocol of the event registration system
 *
 * Project 5: Concurrent TCP-Based University Event Registration System
 *
 * TCP delivers a stream of bytes, not separate messages: one recv() may
 * return half a message, or two messages at once. The protocol therefore
 * sends text LINES ending in '\n'. read_line() keeps unused bytes in a buffer
 * and always returns exactly one complete line.
 *
 * Every server reply starts with a 3-digit status code and a keyword, then
 * fields separated by spaces (a name, which may contain spaces, comes last).
 * Lists use '|' between fields.
 *
 *   on connect                    220 WELCOME <text>          | 503 SERVER_BUSY <text>
 *   AUTH <student_id>             200 AUTH_OK <id> <name>
 *                                 401 AUTH_FAILED <attempts_left> <text>
 *                                 403 TOO_MANY_ATTEMPTS <text>   (then the server disconnects)
 *   LIST                          210 EVENTS <n>, then n lines  <id>|<name>|<capacity>|<registered>
 *   REGISTER <event_id>           201 REGISTERED <id> <place> <capacity> <name>
 *                                 409 DUPLICATE <id> <name>
 *                                 410 FULL <id> <registered> <capacity> <name>
 *                                 404 NO_SUCH_EVENT <id>
 *   MYEVENTS                      211 MYEVENTS <n>, then n lines  <id>|<name>
 *   QUIT                          221 BYE <id>                   (then the server disconnects)
 *   any command before AUTH       403 NOT_AUTHENTICATED <text>
 *   unknown or malformed command  400 BAD_REQUEST <text>
 *   sent by the server on its own 408 TIMEOUT <text>  (idle client)
 *                                 421 SERVER_SHUTDOWN <text>
 */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stddef.h>

#define DEFAULT_PORT        "8080"
#define MAX_LINE            512     /* longest line either side accepts */
#define MAX_ID_LEN          32      /* longest student ID               */

/* Status codes */
#define ST_WELCOME          220
#define ST_AUTH_OK          200
#define ST_REGISTERED       201
#define ST_EVENTS           210
#define ST_MYEVENTS         211
#define ST_BYE              221
#define ST_BAD_REQUEST      400
#define ST_AUTH_FAILED      401
#define ST_FORBIDDEN        403     /* NOT_AUTHENTICATED or TOO_MANY_ATTEMPTS */
#define ST_NO_SUCH_EVENT    404
#define ST_TIMEOUT          408
#define ST_DUPLICATE        409
#define ST_FULL             410
#define ST_SHUTDOWN         421
#define ST_BUSY             503

/* read_line() results other than a line length */
#define LINE_EOF            (-1)    /* the peer closed the connection        */
#define LINE_ERROR          (-2)    /* recv() failed (e.g. connection reset)  */
#define LINE_TIMEOUT        (-3)    /* no data within the socket's timeout    */
#define LINE_TOO_LONG       (-4)    /* a line longer than the buffer (dropped) */

typedef struct {
    int    fd;
    size_t used;                    /* bytes waiting in buf */
    char   buf[MAX_LINE * 2];
} LineReader;

void line_reader_init(LineReader *reader, int fd);

/* Read one line (without "\r\n") into out. Returns its length or a LINE_* code. */
int read_line(LineReader *reader, char *out, size_t size);

/* Send all len bytes (send() may write fewer). Returns 0, or -1 on error. */
int send_all(int fd, const char *data, size_t len);

/* printf-style: format one line, add '\n' and send it. Returns 0 or -1. */
int send_line(int fd, const char *format, ...) __attribute__((format(printf, 2, 3)));

/* The 3-digit status code at the start of a reply, or -1 if there is none. */
int reply_code(const char *line);

#endif

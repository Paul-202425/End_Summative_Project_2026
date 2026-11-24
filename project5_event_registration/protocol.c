/*
 * protocol.c - line-based message framing shared by the server and the client
 */
#define _POSIX_C_SOURCE 200809L

#include "protocol.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>

void line_reader_init(LineReader *reader, int fd)
{
    reader->fd = fd;
    reader->used = 0;
}

int read_line(LineReader *reader, char *out, size_t size)
{
    for (;;) {
        /* 1. Is a complete line already waiting in the buffer? */
        char *newline = memchr(reader->buf, '\n', reader->used);
        if (newline != NULL) {
            size_t line_len = (size_t)(newline - reader->buf);
            size_t text_len = line_len;
            int result;

            if (text_len > 0 && reader->buf[text_len - 1] == '\r')
                text_len--;                         /* accept "\r\n" as well */
            if (text_len >= size) {
                result = LINE_TOO_LONG;
            } else {
                memcpy(out, reader->buf, text_len);
                out[text_len] = '\0';
                result = (int)text_len;
            }
            /* Keep the bytes after the newline for the next call. */
            reader->used -= line_len + 1;
            memmove(reader->buf, newline + 1, reader->used);
            return result;
        }
        if (reader->used == sizeof(reader->buf)) {
            reader->used = 0;                       /* no newline in a full buffer: drop it */
            return LINE_TOO_LONG;
        }

        /* 2. Not yet: receive more bytes. */
        ssize_t got = recv(reader->fd, reader->buf + reader->used,
                           sizeof(reader->buf) - reader->used, 0);
        if (got > 0) {
            reader->used += (size_t)got;
            continue;
        }
        if (got == 0)
            return LINE_EOF;                        /* orderly close by the peer */
        if (errno == EINTR)
            continue;                               /* interrupted by a signal: retry */
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return LINE_TIMEOUT;                    /* SO_RCVTIMEO expired */
        return LINE_ERROR;
    }
}

int send_all(int fd, const char *data, size_t len)
{
    while (len > 0) {
        /* MSG_NOSIGNAL: if the peer has gone, return EPIPE instead of raising SIGPIPE. */
        ssize_t sent = send(fd, data, len, MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += sent;
        len -= (size_t)sent;
    }
    return 0;
}

int send_line(int fd, const char *format, ...)
{
    char line[MAX_LINE * 4];
    va_list args;
    int len;

    va_start(args, format);
    len = vsnprintf(line, sizeof(line) - 1, format, args);
    va_end(args);
    if (len < 0)
        return -1;
    if ((size_t)len > sizeof(line) - 2)
        len = (int)(sizeof(line) - 2);
    line[len++] = '\n';
    return send_all(fd, line, (size_t)len);
}

int reply_code(const char *line)
{
    if (isdigit((unsigned char)line[0]) && isdigit((unsigned char)line[1]) &&
        isdigit((unsigned char)line[2]) && (line[3] == ' ' || line[3] == '\0'))
        return (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
    return -1;
}

/*
 * race_test.c - many simultaneous clients registering at the same moment
 *
 * Project 5 test tool. Usage:
 *   ./race_test [-h HOST] [-p PORT] [-e EVENT_ID] [-n CLIENTS] [-s FIRST] [-S] [-w SECONDS]
 *     -n CLIENTS  number of simultaneous connections (default 10)
 *     -s FIRST    first student number: clients log in as S1001+FIRST, S1002+FIRST, ...
 *     -S          every client logs in as the SAME student (duplicate race)
 *     -w SECONDS  keep all connections open this long after registering (default 0)
 *
 * Every client thread connects and authenticates, then waits at a barrier.
 * When all are ready the barrier releases them together, and they send
 * "REGISTER EVENT_ID" at the same moment. The tool prints every reply,
 * the totals, and the event's count from LIST afterwards. Exit status 0
 * means the event's registered count never exceeded its capacity.
 */
#define _POSIX_C_SOURCE 200809L

#include "protocol.h"

#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_TEST_CLIENTS 32

typedef struct {
    int index;
    char student[MAX_ID_LEN];
    char reply[MAX_LINE];
    int ok;                        /* connected and authenticated */
} Worker;

static const char *host = "127.0.0.1", *port = DEFAULT_PORT;
static int event_id = 101, wait_seconds;
static pthread_barrier_t ready, finished;

static int connect_to(void)
{
    struct addrinfo hints = {0}, *list, *a;
    int fd = -1;

    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &list) != 0)
        return -1;
    for (a = list; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd >= 0 && connect(fd, a->ai_addr, a->ai_addrlen) == 0)
            break;
        if (fd >= 0)
            close(fd);
        fd = -1;
    }
    freeaddrinfo(list);
    return fd;
}

static void *worker(void *arg)
{
    Worker *w = arg;
    LineReader reader;
    char line[MAX_LINE];
    int fd = connect_to();

    if (fd >= 0) {
        line_reader_init(&reader, fd);
        if (read_line(&reader, line, sizeof line) >= 0 && reply_code(line) == ST_WELCOME &&
            send_line(fd, "AUTH %s", w->student) == 0 &&
            read_line(&reader, line, sizeof line) >= 0 && reply_code(line) == ST_AUTH_OK)
            w->ok = 1;
    }
    pthread_barrier_wait(&ready);              /* everyone is connected and logged in */
    if (w->ok) {
        send_line(fd, "REGISTER %d", event_id);   /* all threads send this together */
        if (read_line(&reader, w->reply, sizeof w->reply) < 0)
            snprintf(w->reply, sizeof w->reply, "(no reply)");
    } else {
        snprintf(w->reply, sizeof w->reply, "(could not connect or log in)");
    }
    pthread_barrier_wait(&finished);           /* all connections are still open here */
    if (wait_seconds > 0)
        sleep((unsigned)wait_seconds);
    if (fd >= 0) {
        send_line(fd, "QUIT");
        read_line(&reader, line, sizeof line);
        close(fd);
    }
    return NULL;
}

/* Ask the server for the event's registered count and capacity. */
static int event_count(int *registered, int *capacity)
{
    LineReader reader;
    char line[MAX_LINE];
    int fd = connect_to(), count, found = 0;

    if (fd < 0)
        return 0;
    line_reader_init(&reader, fd);
    read_line(&reader, line, sizeof line);
    send_line(fd, "AUTH S1001");
    read_line(&reader, line, sizeof line);
    send_line(fd, "LIST");
    if (read_line(&reader, line, sizeof line) >= 0 && sscanf(line, "210 EVENTS %d", &count) == 1) {
        for (int i = 0; i < count; i++) {
            int id, cap, reg;
            char name[128];
            if (read_line(&reader, line, sizeof line) >= 0 &&
                sscanf(line, "%d|%127[^|]|%d|%d", &id, name, &cap, &reg) == 4 && id == event_id) {
                *registered = reg;
                *capacity = cap;
                found = 1;
            }
        }
    }
    send_line(fd, "QUIT");
    read_line(&reader, line, sizeof line);
    close(fd);
    return found;
}

int main(int argc, char *argv[])
{
    Worker workers[MAX_TEST_CLIENTS];
    pthread_t threads[MAX_TEST_CLIENTS];
    int clients = 10, first = 0, same = 0, option;
    int registered_ok = 0, full = 0, duplicate = 0, other = 0, reg = 0, cap = 0;

    while ((option = getopt(argc, argv, "h:p:e:n:s:Sw:")) != -1) {
        switch (option) {
        case 'h': host = optarg; break;
        case 'p': port = optarg; break;
        case 'e': event_id = atoi(optarg); break;
        case 'n': clients = atoi(optarg); break;
        case 's': first = atoi(optarg); break;
        case 'S': same = 1; break;
        case 'w': wait_seconds = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-h HOST] [-p PORT] [-e EVENT] [-n CLIENTS] [-s FIRST] [-S] [-w SECONDS]\n", argv[0]);
            return 2;
        }
    }
    if (clients < 1 || clients > MAX_TEST_CLIENTS)
        clients = 10;

    pthread_barrier_init(&ready, NULL, (unsigned)clients);
    pthread_barrier_init(&finished, NULL, (unsigned)clients);
    printf("race_test: %d simultaneous clients register for event %d at the same moment%s\n",
           clients, event_id, same ? " (all as the SAME student)" : "");
    for (int i = 0; i < clients; i++) {
        workers[i] = (Worker){.index = i + 1};
        snprintf(workers[i].student, sizeof workers[i].student, "S%d", 1001 + (same ? first : first + i));
        pthread_create(&threads[i], NULL, worker, &workers[i]);
    }
    for (int i = 0; i < clients; i++)
        pthread_join(threads[i], NULL);

    for (int i = 0; i < clients; i++) {
        int code = reply_code(workers[i].reply);
        printf("  client %2d  %-6s -> %s\n", workers[i].index, workers[i].student, workers[i].reply);
        if (code == ST_REGISTERED) registered_ok++;
        else if (code == ST_FULL) full++;
        else if (code == ST_DUPLICATE) duplicate++;
        else other++;
    }
    printf("Result: %d registered, %d rejected as full, %d rejected as duplicate, %d other\n",
           registered_ok, full, duplicate, other);
    if (!event_count(&reg, &cap)) {
        printf("Could not read event %d from the server\n", event_id);
        return 1;
    }
    printf("Event %d now has %d/%d registered: capacity %s\n", event_id, reg, cap,
           reg <= cap ? "respected" : "EXCEEDED (over-registration!)");
    pthread_barrier_destroy(&ready);
    pthread_barrier_destroy(&finished);
    return reg <= cap ? 0 : 1;
}

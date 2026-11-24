/*
 * server.c - Concurrent TCP university event registration server
 *
 * Project 5: Concurrent TCP-Based University Event Registration System
 *
 * Build:  make server
 * Run:    ./server [-p PORT] [-t IDLE_SECONDS] [-l LOG_FILE] [-f DATA_FILE] [-d DELAY_MS]
 *           -p PORT          TCP port to listen on (default 8080)
 *           -t IDLE_SECONDS  disconnect a client that sends nothing for this long (default 300)
 *           -l LOG_FILE      also append the log to LOG_FILE
 *           -f DATA_FILE     keep registrations in DATA_FILE: loaded at start-up and
 *                            appended to on every new registration (persistent storage)
 *           -d DELAY_MS      testing only: pause inside the registration critical
 *                            section, which makes a race window that the lock must close
 *         Ctrl+C (SIGINT) or SIGTERM shuts the server down gracefully.
 *
 * ---------------------------------------------------------------------------
 * TCP communication
 *   socket() -> setsockopt(SO_REUSEADDR) -> bind(port) -> listen() -> accept().
 *   Each accepted connection is a separate socket. Messages are text lines
 *   (see protocol.h): the client sends one command per line and the server
 *   answers with a status code, so both sides always know where a message ends.
 *
 * Concurrency approach: one POSIX thread per client
 *   The main thread only accepts connections. Every client gets its own
 *   detached thread, which reads that client's commands and answers them, so
 *   a slow or idle client never holds up the others. Up to MAX_CLIENTS (32)
 *   clients are served at once; one more is told "503 SERVER_BUSY".
 *
 * Shared resources and how they are protected
 *   events[i].lock  one mutex PER EVENT. It protects that event's 'registered'
 *                   counter and attendee list. Students registering for
 *                   different events do not block each other.
 *   clients_lock    the table of connected clients (connect, login, disconnect)
 *   data_lock       the registrations file (-f)
 *   log_lock        one log line at a time
 *   Lock order is always events[i].lock -> data_lock -> log_lock, and
 *   clients_lock -> log_lock. No thread ever takes them in the opposite order,
 *   so there is no deadlock.
 *
 * Capacity, duplicates and the "last place" race
 *   register_student() does the duplicate check, the capacity check and the
 *   update inside ONE critical section (holding the event's mutex). If two
 *   students try to take the last place at the same moment, one thread gets
 *   the mutex first, sees a free place and takes it. The other thread then
 *   waits for the mutex, sees registered == capacity and is refused (410 FULL).
 *   The capacity can never be exceeded and no update can be lost. (Built with
 *   -DUNSAFE_NO_LOCK the locks are removed, and the demonstration shows
 *   over-registration.)
 *
 * Unexpected disconnections
 *   recv() returning 0 (the peer closed) or an error such as ECONNRESET ends
 *   that client's thread without affecting anyone else. The client's slot is
 *   freed, and registrations already made stay valid. SIGPIPE is ignored
 *   (and send() uses MSG_NOSIGNAL), so writing to a vanished client cannot
 *   kill the server. Idle clients are disconnected after -t seconds
 *   (SO_RCVTIMEO).
 * ---------------------------------------------------------------------------
 */
#define _POSIX_C_SOURCE 200809L

#include "protocol.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS        32      /* simultaneous connections served          */
#define MAX_CAPACITY       64      /* largest event capacity supported         */
#define MAX_AUTH_ATTEMPTS  3       /* wrong IDs allowed before disconnecting   */

#ifdef UNSAFE_NO_LOCK              /* race demonstration build only */
#define EVENT_LOCK(e)   ((void)(e))
#define EVENT_UNLOCK(e) ((void)(e))
#else
#define EVENT_LOCK(e)   pthread_mutex_lock(&(e)->lock)
#define EVENT_UNLOCK(e) pthread_mutex_unlock(&(e)->lock)
#endif

/* ---------------- registered students (authentication list) ---------------- */
typedef struct {
    const char *id;
    const char *name;
} Student;

static const Student students[] = {
    {"S1001", "Amina"}, {"S1002", "Brian"},  {"S1003", "Chipo"},  {"S1004", "David"},
    {"S1005", "Esi"},   {"S1006", "Farai"},  {"S1007", "Grace"},  {"S1008", "Hassan"},
    {"S1009", "Imani"}, {"S1010", "Jabari"}, {"S1011", "Kemi"},   {"S1012", "Lindiwe"},
};
#define STUDENT_COUNT ((int)(sizeof(students) / sizeof(students[0])))

/* ---------------- events (shared, one mutex each) ---------------- */
typedef struct {
    int id;
    const char *name;
    int capacity;
    int registered;                            /* protected by lock */
    char attendees[MAX_CAPACITY][MAX_ID_LEN];  /* protected by lock */
    pthread_mutex_t lock;
} Event;

static Event events[] = {
    {.id = 101, .name = "AI Workshop",           .capacity = 5},
    {.id = 102, .name = "Cybersecurity Seminar", .capacity = 4},
    {.id = 103, .name = "Research Conference",   .capacity = 6},
};
#define EVENT_COUNT ((int)(sizeof(events) / sizeof(events[0])))

typedef enum { REG_OK, REG_DUPLICATE, REG_FULL, REG_NO_SUCH_EVENT } RegResult;

/* ---------------- connected clients (shared, clients_lock) ---------------- */
typedef struct {
    int in_use;
    int fd;
    int number;                       /* connection number shown in the log */
    char address[48];                 /* client IP:port                     */
    char student_id[MAX_ID_LEN];      /* "" until authenticated             */
} ClientSlot;

static ClientSlot clients[MAX_CLIENTS];
static int active_clients;
static int connections_served;
static pthread_mutex_t clients_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t clients_changed = PTHREAD_COND_INITIALIZER;

/* ---------------- settings and other shared state ---------------- */
static int idle_timeout = 300;              /* -t */
static long registration_delay_ms;          /* -d */
static FILE *log_file;                      /* -l */
static FILE *data_file;                     /* -f */
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t data_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int stop_requested;          /* set by the signal handler, read by all threads */

/* ========================================================================== */
/* Logging: "[HH:MM:SS.mmm] message", to the terminal and to the -l file      */
/* ========================================================================== */
static void log_msg(const char *format, ...) __attribute__((format(printf, 1, 2)));

static void log_msg(const char *format, ...)
{
    char stamp[32], text[1024];
    struct timespec now;
    struct tm local;
    va_list args;

    clock_gettime(CLOCK_REALTIME, &now);
    localtime_r(&now.tv_sec, &local);
    strftime(stamp, sizeof stamp, "%H:%M:%S", &local);
    va_start(args, format);
    vsnprintf(text, sizeof text, format, args);
    va_end(args);

    pthread_mutex_lock(&log_lock);
    printf("[%s.%03ld] %s\n", stamp, now.tv_nsec / 1000000, text);
    fflush(stdout);
    if (log_file) {
        fprintf(log_file, "[%s.%03ld] %s\n", stamp, now.tv_nsec / 1000000, text);
        fflush(log_file);
    }
    pthread_mutex_unlock(&log_lock);
}

/* Log the list of connected clients. Caller holds clients_lock. */
static void log_client_list_locked(void)
{
    char list[2048];
    size_t used = 0;

    used += (size_t)snprintf(list, sizeof list, "Connected clients (%d):%s", active_clients,
                             active_clients ? "" : " none");
    for (int i = 0; i < MAX_CLIENTS && used < sizeof list; i++) {
        if (!clients[i].in_use)
            continue;
        used += (size_t)snprintf(list + used, sizeof list - used, " #%d %s",
                                 clients[i].number,
                                 clients[i].student_id[0] ? clients[i].student_id : "(not logged in)");
    }
    log_msg("%s", list);
}

/* ========================================================================== */
/* Students and events                                                        */
/* ========================================================================== */
static const Student *find_student(const char *id)
{
    for (int i = 0; i < STUDENT_COUNT; i++)
        if (strcasecmp(students[i].id, id) == 0)   /* "s1001" is accepted as S1001 */
            return &students[i];
    return NULL;
}

static Event *find_event(int id)
{
    for (int i = 0; i < EVENT_COUNT; i++)
        if (events[i].id == id)
            return &events[i];
    return NULL;
}

static void sleep_ms(long ms)
{
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
    while (nanosleep(&t, &t) == -1 && errno == EINTR)
        ;
}

/* Append one registration to the data file (persistent storage). */
static void save_registration(int event_id, const char *student_id)
{
    if (data_file == NULL)
        return;
    pthread_mutex_lock(&data_lock);
    fprintf(data_file, "%d,%s\n", event_id, student_id);
    fflush(data_file);
    pthread_mutex_unlock(&data_lock);
}

/*
 * register_student - the critical section that keeps registrations correct.
 * The duplicate check, the capacity check and the update all happen while
 * the event's mutex is held, so they form one atomic step: no other thread
 * can register for this event between "a place is free" and "take it".
 * place/count receive the student's place number and the event's count.
 */
static RegResult register_student(Event *ev, const char *student_id, int save,
                                  int *place, int *count)
{
    RegResult result;

    EVENT_LOCK(ev);
    result = REG_OK;
    for (int i = 0; i < ev->registered; i++) {
        if (strcmp(ev->attendees[i], student_id) == 0) {
            result = REG_DUPLICATE;                    /* already registered */
            break;
        }
    }
    if (result == REG_OK && ev->registered >= ev->capacity)
        result = REG_FULL;                             /* no place left */
    if (result == REG_OK) {
        if (registration_delay_ms > 0)
            sleep_ms(registration_delay_ms);           /* -d: widen the race window */
        snprintf(ev->attendees[ev->registered], MAX_ID_LEN, "%s", student_id);
        ev->registered++;
        *place = ev->registered;
        if (save)
            save_registration(ev->id, student_id);     /* file order = registration order */
    }
    *count = ev->registered;
    EVENT_UNLOCK(ev);
    return result;
}

/* Load registrations saved by an earlier run (-f). */
static void load_registrations(const char *path)
{
    FILE *in = fopen(path, "r");
    char line[128], student_id[MAX_ID_LEN];
    int event_id, loaded = 0, place, count;

    if (in == NULL)
        return;                                        /* no file yet: start empty */
    while (fgets(line, sizeof line, in)) {
        Event *ev;
        const Student *s;
        if (sscanf(line, "%d,%31s", &event_id, student_id) != 2)
            continue;
        ev = find_event(event_id);
        s = find_student(student_id);
        if (ev && s && register_student(ev, s->id, 0, &place, &count) == REG_OK)
            loaded++;
    }
    fclose(in);
    log_msg("Loaded %d saved registration(s) from %s", loaded, path);
}

/* ========================================================================== */
/* One client's session                                                       */
/* ========================================================================== */
typedef struct {
    ClientSlot *slot;
    int fd;
    int number;
    char student_id[MAX_ID_LEN];     /* this thread's own copy */
    const char *name;
    int failed_attempts;
} Session;

static void set_session_student(Session *s, const Student *student)
{
    snprintf(s->student_id, sizeof s->student_id, "%s", student->id);
    s->name = student->name;
    pthread_mutex_lock(&clients_lock);                 /* the client table is shared */
    snprintf(s->slot->student_id, sizeof s->slot->student_id, "%s", student->id);
    log_client_list_locked();
    pthread_mutex_unlock(&clients_lock);
}

static void cmd_auth(Session *s, const char *arg)
{
    const Student *student;
    int left;

    if (s->student_id[0]) {
        send_line(s->fd, "400 BAD_REQUEST already authenticated as %s", s->student_id);
        return;
    }
    student = find_student(arg);
    if (student != NULL) {
        log_msg("Client #%d: AUTH %s accepted (%s)", s->number, student->id, student->name);
        set_session_student(s, student);
        send_line(s->fd, "200 AUTH_OK %s %s", student->id, student->name);
        return;
    }
    s->failed_attempts++;
    left = MAX_AUTH_ATTEMPTS - s->failed_attempts;
    log_msg("Client #%d: AUTH '%s' REJECTED, not a registered student (%d attempt(s) left)",
            s->number, arg, left);
    if (left > 0)
        send_line(s->fd, "401 AUTH_FAILED %d '%s' is not a registered student ID", left, arg);
    else
        send_line(s->fd, "403 TOO_MANY_ATTEMPTS %d failed attempts, disconnecting",
                  MAX_AUTH_ATTEMPTS);
}

static void cmd_list(Session *s)
{
    char reply[2048];
    size_t used = (size_t)snprintf(reply, sizeof reply, "210 EVENTS %d\n", EVENT_COUNT);

    for (int i = 0; i < EVENT_COUNT; i++) {
        int registered;
        EVENT_LOCK(&events[i]);                         /* read a consistent count */
        registered = events[i].registered;
        EVENT_UNLOCK(&events[i]);
        used += (size_t)snprintf(reply + used, sizeof reply - used, "%d|%s|%d|%d\n",
                                 events[i].id, events[i].name, events[i].capacity, registered);
    }
    send_all(s->fd, reply, used);                       /* the whole list in one send */
}

static void cmd_myevents(Session *s)
{
    char lines[1024];
    size_t used = 0;
    int found = 0;

    lines[0] = '\0';
    for (int i = 0; i < EVENT_COUNT; i++) {
        int registered_here = 0;
        EVENT_LOCK(&events[i]);
        for (int j = 0; j < events[i].registered; j++)
            if (strcmp(events[i].attendees[j], s->student_id) == 0)
                registered_here = 1;
        EVENT_UNLOCK(&events[i]);
        if (registered_here) {
            used += (size_t)snprintf(lines + used, sizeof lines - used, "%d|%s\n",
                                     events[i].id, events[i].name);
            found++;
        }
    }
    send_line(s->fd, "211 MYEVENTS %d", found);
    send_all(s->fd, lines, used);
}

static void cmd_register(Session *s, const char *arg)
{
    char *end;
    long event_id = strtol(arg, &end, 10);
    Event *ev;
    int place = 0, count = 0;

    if (arg[0] == '\0' || *end != '\0') {
        send_line(s->fd, "400 BAD_REQUEST event ID must be a number, got '%s'", arg);
        return;
    }
    ev = find_event((int)event_id);
    if (ev == NULL) {
        log_msg("Client #%d: REGISTER %s -> %ld REJECTED (no such event)", s->number, s->student_id, event_id);
        send_line(s->fd, "404 NO_SUCH_EVENT %ld", event_id);
        return;
    }
    switch (register_student(ev, s->student_id, 1, &place, &count)) {
    case REG_OK:
        log_msg("Client #%d: REGISTER %s -> %d %s OK (place %d of %d)",
                s->number, s->student_id, ev->id, ev->name, place, ev->capacity);
        send_line(s->fd, "201 REGISTERED %d %d %d %s", ev->id, place, ev->capacity, ev->name);
        break;
    case REG_DUPLICATE:
        log_msg("Client #%d: REGISTER %s -> %d REJECTED (already registered)", s->number, s->student_id, ev->id);
        send_line(s->fd, "409 DUPLICATE %d %s", ev->id, ev->name);
        break;
    case REG_FULL:
        log_msg("Client #%d: REGISTER %s -> %d REJECTED (full, %d/%d)",
                s->number, s->student_id, ev->id, count, ev->capacity);
        send_line(s->fd, "410 FULL %d %d %d %s", ev->id, count, ev->capacity, ev->name);
        break;
    case REG_NO_SUCH_EVENT:
        break;
    }
}

/* Handle one command line. Returns 1 when the session should end. */
static int handle_command(Session *s, char *line)
{
    char *command = line, *arg;

    while (isspace((unsigned char)*command))
        command++;
    arg = command;
    while (*arg && !isspace((unsigned char)*arg))
        arg++;
    if (*arg) {
        *arg++ = '\0';
        while (isspace((unsigned char)*arg))
            arg++;
        for (char *e = arg + strlen(arg); e > arg && isspace((unsigned char)e[-1]); )
            *--e = '\0';
    }

    if (strcasecmp(command, "QUIT") == 0) {
        send_line(s->fd, "221 BYE %s", s->student_id[0] ? s->student_id : "guest");
        return 1;
    }
    if (strcasecmp(command, "AUTH") == 0) {
        cmd_auth(s, arg);
        return s->failed_attempts >= MAX_AUTH_ATTEMPTS;
    }
    if (strcasecmp(command, "LIST") == 0 || strcasecmp(command, "REGISTER") == 0 ||
        strcasecmp(command, "MYEVENTS") == 0) {
        if (s->student_id[0] == '\0') {                 /* authentication is required */
            log_msg("Client #%d: %s refused, not authenticated", s->number, command);
            send_line(s->fd, "403 NOT_AUTHENTICATED log in first with AUTH <student_id>");
            return 0;
        }
        if (strcasecmp(command, "LIST") == 0)
            cmd_list(s);
        else if (strcasecmp(command, "REGISTER") == 0)
            cmd_register(s, arg);
        else
            cmd_myevents(s);
        return 0;
    }
    send_line(s->fd, "400 BAD_REQUEST unknown command '%s'", command);
    return 0;
}

static void release_client(Session *s, const char *how)
{
    pthread_mutex_lock(&clients_lock);
    close(s->fd);
    s->slot->in_use = 0;
    s->slot->fd = -1;
    s->slot->student_id[0] = '\0';
    active_clients--;
    log_msg("Client #%d (%s) %s", s->number, s->student_id[0] ? s->student_id : "not logged in", how);
    log_client_list_locked();
    pthread_cond_broadcast(&clients_changed);           /* shutdown may be waiting */
    pthread_mutex_unlock(&clients_lock);
}

static void *client_thread(void *arg)
{
    Session s = {.slot = arg};
    LineReader reader;
    char line[MAX_LINE];
    const char *how = "disconnected";

    pthread_mutex_lock(&clients_lock);                  /* copy what this thread needs */
    s.fd = s.slot->fd;
    s.number = s.slot->number;
    pthread_mutex_unlock(&clients_lock);

    line_reader_init(&reader, s.fd);
    send_line(s.fd, "220 WELCOME University Event Registration Server");
    for (;;) {
        int n = read_line(&reader, line, sizeof line);
        if (n == LINE_EOF) {                            /* closed without QUIT */
            how = atomic_load(&stop_requested) ? "disconnected (server shutdown)" : "disconnected UNEXPECTEDLY (connection closed without QUIT)";
            break;
        }
        if (n == LINE_ERROR) {
            how = "disconnected UNEXPECTEDLY (connection reset)";
            break;
        }
        if (n == LINE_TIMEOUT) {
            send_line(s.fd, "408 TIMEOUT no request for %d seconds, disconnecting", idle_timeout);
            how = "timed out (idle) and was disconnected";
            break;
        }
        if (n == LINE_TOO_LONG) {
            send_line(s.fd, "400 BAD_REQUEST line too long");
            continue;
        }
        if (handle_command(&s, line)) {
            how = s.failed_attempts >= MAX_AUTH_ATTEMPTS
                      ? "disconnected after too many failed logins" : "logged out (QUIT)";
            break;
        }
    }
    release_client(&s, how);
    return NULL;
}

/* ========================================================================== */
/* Start-up, accept loop and graceful shutdown                               */
/* ========================================================================== */
static void on_signal(int sig)
{
    (void)sig;
    atomic_store(&stop_requested, 1);   /* only set a flag: lock-free atomics are signal-safe */
}

static int open_listener(int port)
{
    struct sockaddr_in addr;
    int fd = socket(AF_INET, SOCK_STREAM, 0), yes = 1;

    if (fd < 0) {
        perror("socket");
        exit(EXIT_FAILURE);
    }
    /* Allow a quick restart while old connections are still in TIME_WAIT. */
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        perror("bind");
        exit(EXIT_FAILURE);
    }
    if (listen(fd, 64) < 0) {
        perror("listen");
        exit(EXIT_FAILURE);
    }
    return fd;
}

static void accept_client(int listen_fd)
{
    struct sockaddr_in peer;
    socklen_t peer_len = sizeof peer;
    struct timeval timeout = {idle_timeout, 0};
    pthread_attr_t attr;
    pthread_t thread;
    ClientSlot *slot = NULL;
    char address[48], ip[INET_ADDRSTRLEN] = "?";
    int fd = accept(listen_fd, (struct sockaddr *)&peer, &peer_len);

    if (fd < 0) {
        if (errno != EINTR)
            log_msg("accept failed: %s", strerror(errno));
        return;
    }
    inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
    snprintf(address, sizeof address, "%s:%d", ip, ntohs(peer.sin_port));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);   /* idle timeout */

    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS && slot == NULL; i++)
        if (!clients[i].in_use)
            slot = &clients[i];
    if (slot == NULL) {
        pthread_mutex_unlock(&clients_lock);
        log_msg("Connection from %s refused: %d clients already connected", address, MAX_CLIENTS);
        send_line(fd, "503 SERVER_BUSY too many clients, try again later");
        close(fd);
        return;
    }
    slot->in_use = 1;
    slot->fd = fd;
    slot->number = ++connections_served;
    slot->student_id[0] = '\0';
    snprintf(slot->address, sizeof slot->address, "%s", address);
    active_clients++;
    log_msg("Client #%d connected from %s", slot->number, address);
    log_client_list_locked();

    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);  /* frees itself on exit */
    if (pthread_create(&thread, &attr, client_thread, slot) != 0) {
        log_msg("Could not create a thread for client #%d", slot->number);
        slot->in_use = 0;
        active_clients--;
        close(fd);
    }
    pthread_attr_destroy(&attr);
    pthread_mutex_unlock(&clients_lock);
}

static void shutdown_clients(void)
{
    struct timespec deadline;

    pthread_mutex_lock(&clients_lock);
    log_msg("Shutting down: notifying %d connected client(s)", active_clients);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].in_use) {
            send_line(clients[i].fd, "421 SERVER_SHUTDOWN the server is shutting down");
            shutdown(clients[i].fd, SHUT_RDWR);         /* wakes the thread blocked in recv() */
        }
    }
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 5;
    while (active_clients > 0)                          /* wait for every client thread */
        if (pthread_cond_timedwait(&clients_changed, &clients_lock, &deadline) == ETIMEDOUT)
            break;
    pthread_mutex_unlock(&clients_lock);
}

static void print_registrations(void)
{
    log_msg("Final registrations:");
    for (int i = 0; i < EVENT_COUNT; i++) {
        char names[MAX_CAPACITY * (MAX_ID_LEN + 1) + 1] = "";
        size_t used = 0;
        EVENT_LOCK(&events[i]);
        for (int j = 0; j < events[i].registered && used < sizeof names; j++)
            used += (size_t)snprintf(names + used, sizeof names - used, " %s", events[i].attendees[j]);
        log_msg("  %d %-22s %d/%d:%s", events[i].id, events[i].name, events[i].registered,
                events[i].capacity, events[i].registered ? names : " (none)");
        EVENT_UNLOCK(&events[i]);
    }
}

static void usage(const char *program)
{
    fprintf(stderr, "Usage: %s [-p PORT] [-t IDLE_SECONDS] [-l LOG_FILE] [-f DATA_FILE] [-d DELAY_MS]\n",
            program);
    exit(EXIT_FAILURE);
}

int main(int argc, char *argv[])
{
    struct sigaction action;
    const char *data_path = NULL;
    int port = atoi(DEFAULT_PORT), listen_fd, option;

    while ((option = getopt(argc, argv, "p:t:l:f:d:")) != -1) {
        switch (option) {
        case 'p': port = atoi(optarg); break;
        case 't': idle_timeout = atoi(optarg); break;
        case 'l':
            log_file = fopen(optarg, "a");
            if (log_file == NULL) { perror(optarg); return EXIT_FAILURE; }
            break;
        case 'f': data_path = optarg; break;
        case 'd': registration_delay_ms = atol(optarg); break;
        default: usage(argv[0]);
        }
    }
    if (port <= 0 || port > 65535 || idle_timeout <= 0 || registration_delay_ms < 0)
        usage(argv[0]);

    /* Ctrl+C / SIGTERM: graceful shutdown. No SA_RESTART, so poll() returns EINTR. */
    memset(&action, 0, sizeof action);
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    signal(SIGPIPE, SIG_IGN);                 /* a vanished client must not kill the server */

    for (int i = 0; i < EVENT_COUNT; i++)
        pthread_mutex_init(&events[i].lock, NULL);
    if (data_path) {
        load_registrations(data_path);
        data_file = fopen(data_path, "a");
        if (data_file == NULL) { perror(data_path); return EXIT_FAILURE; }
    }

    listen_fd = open_listener(port);
#ifdef UNSAFE_NO_LOCK
    log_msg("WARNING: built with -DUNSAFE_NO_LOCK - event locks are DISABLED (race demonstration only)");
#endif
    log_msg("Event registration server listening on port %d (idle timeout %d s%s)", port, idle_timeout,
            registration_delay_ms ? ", test delay in registration" : "");
    for (int i = 0; i < EVENT_COUNT; i++)
        log_msg("  Event %d %-22s capacity %d, registered %d", events[i].id, events[i].name,
                events[i].capacity, events[i].registered);

    while (!atomic_load(&stop_requested)) {
        struct pollfd pfd = {.fd = listen_fd, .events = POLLIN};
        int ready = poll(&pfd, 1, 500);       /* wake up twice a second to check stop_requested */
        if (ready > 0)
            accept_client(listen_fd);
        else if (ready < 0 && errno != EINTR)
            log_msg("poll failed: %s", strerror(errno));
    }

    close(listen_fd);                         /* no new connections */
    shutdown_clients();
    print_registrations();
    log_msg("Server stopped after serving %d connection(s)", connections_served);
    for (int i = 0; i < EVENT_COUNT; i++)
        pthread_mutex_destroy(&events[i].lock);
    if (data_file)
        fclose(data_file);
    if (log_file)
        fclose(log_file);
    return EXIT_SUCCESS;
}

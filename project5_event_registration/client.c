/*
 * client.c - TCP client for the university event registration server
 *
 * Project 5: Concurrent TCP-Based University Event Registration System
 *
 * Build:  make client
 * Run:    ./client [HOST] [PORT]          (defaults: 127.0.0.1 8080)
 *
 * The client connects to the server, asks for the student ID and sends it for
 * authentication (up to 3 attempts; the server decides). After logging in it
 * shows the events and a menu: view events, register, list own registrations,
 * exit. Every server reply starts with a status code, and the client handles
 * each case: failed login, unknown event, duplicate registration, full event.
 *
 * While waiting for the user to type, the client watches the keyboard AND
 * the socket with poll(). If the server shuts down (421), drops an idle
 * session (408) or the connection breaks, the client says so immediately
 * instead of discovering it only on the next request.
 *
 * Input may also be piped in for testing; it is then echoed after each prompt
 * so the transcript shows what was "typed".
 */
#define _POSIX_C_SOURCE 200809L

#include "protocol.h"

#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define REPLY_TIMEOUT_SECONDS 15

static int server_fd = -1;
static LineReader reader;
static char student_id[MAX_ID_LEN] = "";
static int echo_input;                 /* stdin is not a terminal */

/* ------------------------------------------------------------------ */
/* Connection                                                         */
/* ------------------------------------------------------------------ */
static int connect_to_server(const char *host, const char *port)
{
    struct addrinfo hints = {0}, *list, *a;
    int fd = -1, rc;

    hints.ai_family = AF_UNSPEC;        /* IPv4 or IPv6 */
    hints.ai_socktype = SOCK_STREAM;    /* TCP */
    rc = getaddrinfo(host, port, &hints, &list);
    if (rc != 0) {
        fprintf(stderr, "Cannot resolve %s: %s\n", host, gai_strerror(rc));
        return -1;
    }
    for (a = list; a != NULL; a = a->ai_next) {   /* try each address in turn */
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(list);
    return fd;
}

static void close_connection(void)
{
    if (server_fd >= 0) {
        close(server_fd);
        server_fd = -1;
    }
}

/* The server ended the session on its own (shutdown, idle timeout, lost link). */
static void server_went_away(const char *line)
{
    int code = line ? reply_code(line) : -1;

    if (code == ST_SHUTDOWN)
        printf("\nThe server is shutting down. Your registrations are saved.\n");
    else if (code == ST_TIMEOUT)
        printf("\nThe server closed the session because it was idle for too long.\n");
    else
        printf("\nThe connection to the server was lost.\n");
    close_connection();
    printf("Registration session closed. Goodbye%s%s.\n", student_id[0] ? ", " : "", student_id);
    exit(EXIT_FAILURE);
}

/* Read one reply line; leave if the connection is gone. */
static void read_reply(char *line, size_t size)
{
    int n = read_line(&reader, line, size);

    if (n == LINE_TIMEOUT) {
        printf("\nThe server did not answer within %d seconds.\n", REPLY_TIMEOUT_SECONDS);
        server_went_away(NULL);
    }
    if (n < 0)
        server_went_away(NULL);
    if (reply_code(line) == ST_SHUTDOWN || reply_code(line) == ST_TIMEOUT)
        server_went_away(line);
}

/* Send one command and read the first line of the reply. */
static int request(char *reply, size_t size, const char *format, ...)
{
    char command[MAX_LINE];
    va_list args;

    va_start(args, format);
    vsnprintf(command, sizeof command, format, args);
    va_end(args);
    if (send_line(server_fd, "%s", command) < 0)
        server_went_away(NULL);
    read_reply(reply, size);
    return reply_code(reply);
}

/* ------------------------------------------------------------------ */
/* Keyboard input                                                     */
/* ------------------------------------------------------------------ */

/* Prompt and read one line from the user. Returns 0 at end of input. While
 * waiting, any message from the server (shutdown, timeout) is handled. */
static int ask(const char *prompt, char *out, size_t size)
{
    printf("%s", prompt);
    fflush(stdout);
    for (;;) {
        struct pollfd fds[2] = {{.fd = STDIN_FILENO, .events = POLLIN},
                                {.fd = server_fd, .events = POLLIN}};
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        if (fds[1].revents) {                  /* the server spoke first: it is leaving */
            char line[MAX_LINE];
            int n = read_line(&reader, line, sizeof line);
            server_went_away(n >= 0 ? line : NULL);
        }
        if (fds[0].revents) {
            if (fgets(out, (int)size, stdin) == NULL)
                return 0;
            out[strcspn(out, "\r\n")] = '\0';
            if (echo_input)
                printf("%s\n", out);
            return 1;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Commands                                                           */
/* ------------------------------------------------------------------ */
static void show_events(void)
{
    char reply[MAX_LINE];
    int count;

    if (request(reply, sizeof reply, "LIST") != ST_EVENTS || sscanf(reply, "210 EVENTS %d", &count) != 1) {
        printf("Could not get the list of events: %s\n", reply);
        return;
    }
    printf("\nAvailable university events:\n");
    printf("  %-4s %-24s %8s %11s %12s  %s\n", "ID", "Event", "Capacity", "Registered", "Places left", "Status");
    for (int i = 0; i < count; i++) {
        int id, capacity, registered;
        char name[128];
        read_reply(reply, sizeof reply);
        if (sscanf(reply, "%d|%127[^|]|%d|%d", &id, name, &capacity, &registered) != 4)
            continue;
        printf("  %-4d %-24s %8d %11d %12d  %s\n", id, name, capacity, registered,
               capacity - registered, registered >= capacity ? "FULL" : "OPEN");
    }
}

static void register_for_event(void)
{
    char input[64], reply[MAX_LINE], name[128] = "";
    int id = 0, place = 0, capacity = 0, registered = 0;

    if (!ask("Enter the ID of the event to register for: ", input, sizeof input))
        return;
    switch (request(reply, sizeof reply, "REGISTER %s", input)) {
    case ST_REGISTERED:
        sscanf(reply, "201 REGISTERED %d %d %d %127[^\n]", &id, &place, &capacity, name);
        printf("Registration successful: you have place %d of %d at %d %s.\n", place, capacity, id, name);
        break;
    case ST_DUPLICATE:
        sscanf(reply, "409 DUPLICATE %d %127[^\n]", &id, name);
        printf("Registration rejected: you are already registered for %d %s.\n", id, name);
        break;
    case ST_FULL:
        sscanf(reply, "410 FULL %d %d %d %127[^\n]", &id, &registered, &capacity, name);
        printf("Registration rejected: %d %s is full (%d of %d places taken).\n", id, name, registered, capacity);
        break;
    case ST_NO_SUCH_EVENT:
        printf("Registration rejected: there is no event with ID %s.\n", input);
        break;
    case ST_BAD_REQUEST:
        printf("Registration rejected: '%s' is not a valid event ID (use a number from the list).\n", input);
        break;
    default:
        printf("Unexpected reply from the server: %s\n", reply);
    }
}

static void show_my_events(void)
{
    char reply[MAX_LINE];
    int count;

    if (request(reply, sizeof reply, "MYEVENTS") != ST_MYEVENTS || sscanf(reply, "211 MYEVENTS %d", &count) != 1) {
        printf("Could not get your registrations: %s\n", reply);
        return;
    }
    if (count == 0)
        printf("You are not registered for any event yet.\n");
    else
        printf("You are registered for %d event(s):\n", count);
    for (int i = 0; i < count; i++) {
        int id;
        char name[128];
        read_reply(reply, sizeof reply);
        if (sscanf(reply, "%d|%127[^\n]", &id, name) == 2)
            printf("  %d %s\n", id, name);
    }
}

/* Returns 1 after a successful login. */
static int authenticate(void)
{
    char input[MAX_LINE], reply[MAX_LINE], id[MAX_ID_LEN], name[128];
    int left;

    for (;;) {
        if (!ask("Enter your student ID: ", input, sizeof input))
            return 0;
        if (input[0] == '\0' || strchr(input, ' ')) {
            printf("Please type your student ID (for example S1001).\n");
            continue;
        }
        switch (request(reply, sizeof reply, "AUTH %s", input)) {
        case ST_AUTH_OK:
            if (sscanf(reply, "200 AUTH_OK %31s %127[^\n]", id, name) == 2) {
                snprintf(student_id, sizeof student_id, "%s", id);
                printf("Authentication successful. Welcome, %s (%s)!\n", name, student_id);
                return 1;
            }
            printf("Unexpected reply from the server: %s\n", reply);
            return 0;
        case ST_AUTH_FAILED:
            left = 0;
            sscanf(reply, "401 AUTH_FAILED %d", &left);
            printf("Authentication failed: '%s' is not a registered student ID. %d attempt(s) left.\n",
                   input, left);
            break;
        case ST_FORBIDDEN:
            printf("Authentication failed: too many unsuccessful attempts. The server closed the connection.\n");
            return 0;
        default:
            printf("Unexpected reply from the server: %s\n", reply);
            return 0;
        }
    }
}

int main(int argc, char *argv[])
{
    const char *host = argc > 1 ? argv[1] : "127.0.0.1";
    const char *port = argc > 2 ? argv[2] : DEFAULT_PORT;
    struct timeval timeout = {REPLY_TIMEOUT_SECONDS, 0};
    char line[MAX_LINE], choice[32];

    signal(SIGPIPE, SIG_IGN);
    /* stdin unbuffered: fgets() then never holds typed lines that poll() cannot see. */
    setvbuf(stdin, NULL, _IONBF, 0);
    echo_input = !isatty(STDIN_FILENO);
    server_fd = connect_to_server(host, port);
    if (server_fd < 0) {
        fprintf(stderr, "Could not connect to the registration server at %s:%s (%s).\n",
                host, port, strerror(errno));
        return EXIT_FAILURE;
    }
    setsockopt(server_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    line_reader_init(&reader, server_fd);

    read_reply(line, sizeof line);                    /* greeting */
    if (reply_code(line) == ST_BUSY) {
        printf("The server is busy (too many students connected). Please try again later.\n");
        close_connection();
        return EXIT_FAILURE;
    }
    if (reply_code(line) != ST_WELCOME) {
        printf("Unexpected greeting from the server: %s\n", line);
        close_connection();
        return EXIT_FAILURE;
    }
    printf("Connected to the University Event Registration Server at %s:%s\n", host, port);

    if (!authenticate()) {
        if (server_fd >= 0)
            send_line(server_fd, "QUIT");          /* harmless if the server already closed */
        close_connection();
        printf("Registration session closed.\n");
        return EXIT_FAILURE;
    }
    show_events();

    for (;;) {
        printf("\nMenu: 1) View events  2) Register for an event  3) My registrations  4) Exit\n");
        if (!ask("Choose an option [1-4]: ", choice, sizeof choice))
            break;                                    /* end of input counts as Exit */
        if (strcmp(choice, "1") == 0)
            show_events();
        else if (strcmp(choice, "2") == 0)
            register_for_event();
        else if (strcmp(choice, "3") == 0)
            show_my_events();
        else if (strcmp(choice, "4") == 0)
            break;
        else
            printf("Please choose 1, 2, 3 or 4.\n");
    }

    /* Graceful exit: tell the server, wait for its goodbye, close the socket. */
    if (request(line, sizeof line, "QUIT") != ST_BYE)
        printf("Unexpected reply from the server: %s\n", line);
    close_connection();
    printf("Registration session closed. Goodbye, %s.\n", student_id);
    return EXIT_SUCCESS;
}

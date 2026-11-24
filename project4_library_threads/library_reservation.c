/*
 * library_reservation.c - Multithreaded library book reservation system
 *
 * Project 4: Developing a Multithreaded Library Book Reservation System in C
 *
 * Three POSIX threads share one reservation queue (a circular buffer that can
 * hold 5 requests):
 *   student thread (producer)  creates 15 reservation requests, 1 s each, with
 *                              IDs 1, 2, 3, ... and a book ID, and adds them to
 *                              the queue, waiting whenever the queue is full
 *   staff thread   (consumer)  takes the oldest request, processes it for 3 s,
 *                              approves it if the book ID is even (available)
 *                              and rejects it if odd; waits when the queue is empty
 *   monitor thread             every 4 s prints the shared statistics
 *
 * Build:  gcc -Wall -Wextra -O2 -pthread -o library_reservation library_reservation.c
 * Run:    ./library_reservation [--speed N] [--seed S]
 *           --speed N  run N times faster, for testing (default 1: real 1/3/4 s timing)
 *           --seed S   seed for the generated book IDs (default 2026)
 *
 * ---------------------------------------------------------------------------
 * How shared memory is protected
 *   All shared data (the queue and every counter) is protected by ONE mutex,
 *   library_lock. A thread locks it before reading or changing any of that
 *   data and unlocks it straight afterwards. With a single lock the monitor
 *   always sees one consistent state: submitted = processed + queued + in progress.
 *
 * How the condition variables coordinate the threads (all used with library_lock)
 *   not_full        The student waits on it while the queue holds 5 requests.
 *                   The staff signals it after removing a request.
 *   not_empty       The staff waits on it while the queue is empty. The student
 *                   signals it after adding a request, and broadcasts it once
 *                   it has finished so the staff can notice there is no more work.
 *   monitor_wakeup  The monitor waits on it with a 4 s timeout
 *                   (pthread_cond_timedwait). The staff signals it when all work
 *                   is done, so the monitor stops at once.
 *   pthread_cond_wait() releases the mutex while the thread sleeps and locks it
 *   again before returning. Every wait sits in a while loop that re-checks the
 *   condition, so a spurious wake-up, or another thread getting there first,
 *   can never let a full queue overflow or an empty queue be read.
 *
 * Rules that prevent races and deadlock
 *   - No thread sleeps (the 1 s / 3 s work) while holding library_lock.
 *   - log_lock serialises output lines. It is only ever taken while
 *     library_lock is held or alone, never the other way round, so the two
 *     locks cannot deadlock.
 *
 * How the program ends
 *   1. The student sets producer_done after the 15th request and broadcasts
 *      not_empty.
 *   2. The staff finishes when the queue is empty AND producer_done is set. It
 *      then sets consumer_done and signals monitor_wakeup.
 *   3. The monitor sees consumer_done, prints its last report and returns.
 *   4. main joins all three threads (pthread_join), prints the final summary,
 *      checks that the numbers are consistent and destroys the mutexes and
 *      condition variables.
 * ---------------------------------------------------------------------------
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The values required by the brief. Tests may override them with -D at
 * compile time (for example a faster staff, to exercise the empty-queue wait). */
#ifndef QUEUE_CAPACITY
#define QUEUE_CAPACITY      5      /* maximum pending requests                */
#endif
#ifndef TOTAL_RESERVATIONS
#define TOTAL_RESERVATIONS  15     /* requests made before the program ends   */
#endif
#ifndef SUBMIT_TIME_MS
#define SUBMIT_TIME_MS      1000   /* the student needs 1 s per request       */
#endif
#ifndef PROCESS_TIME_MS
#define PROCESS_TIME_MS     3000   /* the staff needs 3 s per request         */
#endif
#ifndef MONITOR_PERIOD_MS
#define MONITOR_PERIOD_MS   4000   /* the monitor reports every 4 s           */
#endif
#define FIRST_BOOK_ID       100    /* book IDs are 100 .. 199                 */
#define BOOK_COUNT          100

/* Stop with a message if a pthread call fails (they return an error number). */
#define CHECK(call)                                                          \
    do {                                                                     \
        int rc_ = (call);                                                    \
        if (rc_ != 0) {                                                      \
            fprintf(stderr, "%s failed: %s\n", #call, strerror(rc_));        \
            exit(EXIT_FAILURE);                                              \
        }                                                                    \
    } while (0)

typedef struct {
    int reservation_id;    /* unique, increasing: 1, 2, 3, ... */
    int book_id;
} Reservation;

/* Circular buffer: head = oldest request, tail = next free slot. */
typedef struct {
    Reservation slot[QUEUE_CAPACITY];
    int head;
    int tail;
    int count;
} ReservationQueue;

typedef enum { PENDING, APPROVED, REJECTED } Outcome;

/* What happened to each reservation, for the final report. */
typedef struct {
    int book_id;
    Outcome outcome;
    double submitted_at;   /* entered the queue        */
    double started_at;     /* taken by the staff       */
    double finished_at;    /* approved or rejected     */
} Record;

/* ---------- shared data: only touched while library_lock is held ---------- */
static ReservationQueue queue;
static int total_submitted, total_processed, total_approved, total_rejected;
static int in_progress;        /* reservation being processed, 0 = none */
static int producer_done;      /* the student has submitted everything  */
static int consumer_done;      /* the staff has processed everything    */
static int times_queue_full;   /* how often the student had to wait     */
static int peak_queue_size;
static Record records[TOTAL_RESERVATIONS + 1];

static pthread_mutex_t library_lock;
static pthread_cond_t  not_full, not_empty, monitor_wakeup;
static pthread_mutex_t log_lock;   /* one output line at a time */

/* ---------- set once in main before the threads start, then only read ---------- */
static struct timespec start_time;
static double speed = 1.0;         /* --speed: time runs this many times faster */
static unsigned int book_seed = 2026;

/* ========================================================================== */
/* Time helpers. Times are shown in simulated seconds, the same at any speed. */
/* ========================================================================== */
static double sim_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return ((double)(now.tv_sec - start_time.tv_sec) +
            (double)(now.tv_nsec - start_time.tv_nsec) / 1e9) * speed;
}

static void sleep_ms(long ms)
{
    double seconds = (double)ms / 1000.0 / speed;
    struct timespec request, remaining;

    request.tv_sec = (time_t)seconds;
    request.tv_nsec = (long)((seconds - (double)request.tv_sec) * 1e9);
    while (nanosleep(&request, &remaining) == -1 && errno == EINTR)
        request = remaining;
}

static void add_ms(struct timespec *t, long ms)
{
    long long ns = (long long)((double)ms * 1e6 / speed);

    t->tv_sec += (time_t)(ns / 1000000000LL);
    t->tv_nsec += (long)(ns % 1000000000LL);
    if (t->tv_nsec >= 1000000000L) {
        t->tv_sec += 1;
        t->tv_nsec -= 1000000000L;
    }
}

/* ========================================================================== */
/* Thread-safe logging: each message is printed whole, with time and thread.  */
/* ========================================================================== */
static void log_msg(const char *who, const char *format, ...)
{
    va_list args;

    pthread_mutex_lock(&log_lock);
    printf("[%6.2fs] %-8s ", sim_time(), who);
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    fflush(stdout);
    pthread_mutex_unlock(&log_lock);
}

/* ========================================================================== */
/* Circular buffer operations. The caller must hold library_lock and must     */
/* have checked that the queue is not full (push) / not empty (pop).          */
/* ========================================================================== */
static void queue_push(ReservationQueue *q, Reservation r)
{
    q->slot[q->tail] = r;
    q->tail = (q->tail + 1) % QUEUE_CAPACITY;    /* wrap around at the end */
    q->count++;
}

static Reservation queue_pop(ReservationQueue *q)
{
    Reservation r = q->slot[q->head];
    q->head = (q->head + 1) % QUEUE_CAPACITY;
    q->count--;
    return r;
}

/* Write the queued reservation IDs, oldest first, e.g. "[#3 #4 #5]". */
static const char *queue_contents(const ReservationQueue *q, char *buf, size_t size)
{
    size_t used = (size_t)snprintf(buf, size, "[");

    for (int i = 0; i < q->count && used < size; i++) {
        int index = (q->head + i) % QUEUE_CAPACITY;
        used += (size_t)snprintf(buf + used, size - used, i ? " #%d" : "#%d",
                                 q->slot[index].reservation_id);
    }
    if (used < size)
        snprintf(buf + used, size - used, "]");
    return buf;
}

/* ========================================================================== */
/* Student thread (producer)                                                  */
/* ========================================================================== */
static void *student_thread(void *arg)
{
    unsigned int seed = book_seed;
    char contents[64];

    (void)arg;
    for (int id = 1; id <= TOTAL_RESERVATIONS; id++) {
        int book_id = FIRST_BOOK_ID + rand_r(&seed) % BOOK_COUNT;

        log_msg("STUDENT", "Preparing reservation #%d for book %d (takes %g s)",
                id, book_id, SUBMIT_TIME_MS / 1000.0);
        sleep_ms(SUBMIT_TIME_MS);               /* the 1 s of work: lock NOT held */

        pthread_mutex_lock(&library_lock);
        if (queue.count == QUEUE_CAPACITY) {
            times_queue_full++;
            log_msg("STUDENT", "Queue FULL %s %d/%d: reservation #%d waits for a free slot",
                    queue_contents(&queue, contents, sizeof contents),
                    queue.count, QUEUE_CAPACITY, id);
        }
        while (queue.count == QUEUE_CAPACITY)   /* full: sleep until the staff frees a slot */
            pthread_cond_wait(&not_full, &library_lock);

        queue_push(&queue, (Reservation){ id, book_id });
        total_submitted++;
        records[id].book_id = book_id;
        records[id].outcome = PENDING;
        records[id].submitted_at = sim_time();
        if (queue.count > peak_queue_size)
            peak_queue_size = queue.count;
        log_msg("STUDENT", "Submitted reservation #%d (book %d)   queue %s %d/%d",
                id, book_id, queue_contents(&queue, contents, sizeof contents),
                queue.count, QUEUE_CAPACITY);
        pthread_cond_signal(&not_empty);        /* wake the staff if it waits on an empty queue */
        pthread_mutex_unlock(&library_lock);
    }

    pthread_mutex_lock(&library_lock);
    producer_done = 1;
    log_msg("STUDENT", "All %d reservations submitted; student thread ends", TOTAL_RESERVATIONS);
    pthread_cond_broadcast(&not_empty);         /* a waiting staff must see producer_done */
    pthread_mutex_unlock(&library_lock);
    pthread_exit(NULL);
}

/* ========================================================================== */
/* Library staff thread (consumer)                                            */
/* ========================================================================== */
static void *staff_thread(void *arg)
{
    char contents[64];

    (void)arg;
    for (;;) {
        Reservation r;
        int available;

        pthread_mutex_lock(&library_lock);
        if (queue.count == 0 && !producer_done)
            log_msg("STAFF", "Queue EMPTY: waiting for reservation requests");
        while (queue.count == 0 && !producer_done)  /* empty: sleep until a request arrives */
            pthread_cond_wait(&not_empty, &library_lock);
        if (queue.count == 0) {                     /* empty and the student is finished */
            pthread_mutex_unlock(&library_lock);
            break;
        }
        r = queue_pop(&queue);
        in_progress = r.reservation_id;
        records[r.reservation_id].started_at = sim_time();
        log_msg("STAFF", "Took reservation #%d (book %d) for processing   queue %s %d/%d",
                r.reservation_id, r.book_id, queue_contents(&queue, contents, sizeof contents),
                queue.count, QUEUE_CAPACITY);
        pthread_cond_signal(&not_full);             /* a slot is free: wake a waiting student */
        pthread_mutex_unlock(&library_lock);

        sleep_ms(PROCESS_TIME_MS);                  /* the 3 s of work: lock NOT held */
        available = (r.book_id % 2 == 0);           /* even book ID = available */

        pthread_mutex_lock(&library_lock);
        total_processed++;
        in_progress = 0;
        if (available) {
            total_approved++;
            records[r.reservation_id].outcome = APPROVED;
        } else {
            total_rejected++;
            records[r.reservation_id].outcome = REJECTED;
        }
        records[r.reservation_id].finished_at = sim_time();
        log_msg("STAFF", "Reservation #%d %s: book %d is %s",
                r.reservation_id, available ? "APPROVED" : "REJECTED", r.book_id,
                available ? "available (even ID)" : "unavailable (odd ID)");
        pthread_mutex_unlock(&library_lock);
    }

    pthread_mutex_lock(&library_lock);
    consumer_done = 1;
    log_msg("STAFF", "Queue empty and no more requests coming; staff thread ends");
    pthread_cond_signal(&monitor_wakeup);           /* the monitor can stop now */
    pthread_mutex_unlock(&library_lock);
    pthread_exit(NULL);
}

/* ========================================================================== */
/* Monitoring thread                                                          */
/* ========================================================================== */

/* Print one report. Called with library_lock held, so every value printed  */
/* belongs to the same moment and matches the log lines around it.          */
static void print_report(const char *title)
{
    char contents[64];
    char working[32] = "none";

    if (in_progress)
        snprintf(working, sizeof working, "#%d", in_progress);
    pthread_mutex_lock(&log_lock);
    printf("[%6.2fs] MONITOR  ------------- %s -------------\n", sim_time(), title);
    printf("                   Total reservations submitted : %d\n", total_submitted);
    printf("                   Total reservations processed : %d\n", total_processed);
    printf("                   Approved reservations        : %d\n", total_approved);
    printf("                   Rejected reservations        : %d\n", total_rejected);
    printf("                   Current queue size           : %d/%d %s (head=%d tail=%d)\n",
           queue.count, QUEUE_CAPACITY, queue_contents(&queue, contents, sizeof contents),
           queue.head, queue.tail);
    printf("                   Being processed              : %s\n", working);
    fflush(stdout);
    pthread_mutex_unlock(&log_lock);
}

static void *monitor_thread(void *arg)
{
    struct timespec next_report = start_time;  /* fixed 4 s schedule, so no drift */
    int number = 0;
    char title[32];

    (void)arg;
    pthread_mutex_lock(&library_lock);
    while (!consumer_done) {
        int rc = 0;

        add_ms(&next_report, MONITOR_PERIOD_MS);
        /* Sleep until the next report time, unless all work finishes first.
         * The wait releases library_lock, so the other threads run freely. */
        while (!consumer_done && rc != ETIMEDOUT)
            rc = pthread_cond_timedwait(&monitor_wakeup, &library_lock, &next_report);
        if (consumer_done)
            break;
        /* The monitor only reads the shared data, and only while holding the
         * lock (for well under a millisecond), so it never changes or slows down
         * submission and processing. */
        snprintf(title, sizeof title, "Report %d", ++number);
        print_report(title);
    }
    print_report("Final report");
    log_msg("MONITOR", "All reservations processed; monitor thread ends");
    pthread_mutex_unlock(&library_lock);
    pthread_exit(NULL);
}

/* ========================================================================== */
/* Final summary and consistency checks (runs after all threads have ended)   */
/* ========================================================================== */
static int print_summary(void)
{
    static const char *names[] = { "PENDING", "APPROVED", "REJECTED" };
    double total_wait = 0.0;
    int even_books = 0, problems = 0;

    printf("\n==================== Reservation summary ====================\n");
    printf("  ID   Book   Outcome    Submitted   Taken by staff   Finished   Waited in queue\n");
    for (int id = 1; id <= TOTAL_RESERVATIONS; id++) {
        Record *rec = &records[id];
        double waited = rec->started_at - rec->submitted_at;

        total_wait += waited;
        even_books += (rec->book_id % 2 == 0);
        printf("  #%-3d %-6d %-10s %7.2fs %13.2fs %11.2fs %12.2fs\n", id, rec->book_id,
               names[rec->outcome], rec->submitted_at, rec->started_at,
               rec->finished_at, waited);
        if (rec->outcome == PENDING)
            problems++;
    }
    printf("\n  Reservations submitted / processed : %d / %d\n", total_submitted, total_processed);
    printf("  Approved / rejected                : %d / %d\n", total_approved, total_rejected);
    printf("  Times the student found queue full : %d\n", times_queue_full);
    printf("  Largest queue size reached         : %d (capacity %d)\n", peak_queue_size, QUEUE_CAPACITY);
    printf("  Average time waiting in the queue  : %.2f s\n", total_wait / TOTAL_RESERVATIONS);
    printf("  Total running time                 : %.2f s\n", sim_time());

    /* Every request must have been handled exactly once. */
    if (total_submitted != TOTAL_RESERVATIONS || total_processed != TOTAL_RESERVATIONS ||
        total_approved + total_rejected != total_processed || total_approved != even_books ||
        queue.count != 0 || peak_queue_size > QUEUE_CAPACITY)
        problems++;
    printf("  Consistency checks                 : %s\n", problems ? "FAILED" : "all passed");
    return problems;
}

/* ========================================================================== */
/* main                                                                       */
/* ========================================================================== */
static void usage(const char *program)
{
    fprintf(stderr, "Usage: %s [--speed N] [--seed S]\n"
                    "  --speed N  run N times faster (testing only; default 1)\n"
                    "  --seed S   seed for the generated book IDs (default 2026)\n", program);
    exit(EXIT_FAILURE);
}

int main(int argc, char *argv[])
{
    pthread_t student, staff, monitor;
    pthread_condattr_t clock_attr;
    int problems;

    for (int i = 1; i < argc; i++) {
        char *end;
        if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
            speed = strtod(argv[++i], &end);
            if (*end != '\0' || !(speed > 0.0))
                usage(argv[0]);
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            book_seed = (unsigned int)strtoul(argv[++i], &end, 10);
            if (*end != '\0')
                usage(argv[0]);
        } else {
            usage(argv[0]);
        }
    }

    /* Initialise the synchronisation objects. monitor_wakeup measures its
     * timeout on CLOCK_MONOTONIC, which is not affected by clock changes. */
    CHECK(pthread_mutex_init(&library_lock, NULL));
    CHECK(pthread_mutex_init(&log_lock, NULL));
    CHECK(pthread_cond_init(&not_full, NULL));
    CHECK(pthread_cond_init(&not_empty, NULL));
    CHECK(pthread_condattr_init(&clock_attr));
    CHECK(pthread_condattr_setclock(&clock_attr, CLOCK_MONOTONIC));
    CHECK(pthread_cond_init(&monitor_wakeup, &clock_attr));
    CHECK(pthread_condattr_destroy(&clock_attr));

    printf("=============== Library Book Reservation System ===============\n");
    printf("Queue capacity %d | %d reservations | submit %g s | process %g s | monitor every %g s\n",
           QUEUE_CAPACITY, TOTAL_RESERVATIONS, SUBMIT_TIME_MS / 1000.0, PROCESS_TIME_MS / 1000.0,
           MONITOR_PERIOD_MS / 1000.0);
    printf("Rule: even book ID = available (APPROVED), odd book ID = unavailable (REJECTED)\n");
    if (speed != 1.0)
        printf("Test mode: running %.0f times faster (times below are simulated seconds)\n", speed);
    printf("\n");

    clock_gettime(CLOCK_MONOTONIC, &start_time);
    log_msg("MAIN", "Starting the student (producer), staff (consumer) and monitor threads");
    CHECK(pthread_create(&student, NULL, student_thread, NULL));
    CHECK(pthread_create(&staff, NULL, staff_thread, NULL));
    CHECK(pthread_create(&monitor, NULL, monitor_thread, NULL));

    /* Wait for every thread to finish. */
    CHECK(pthread_join(student, NULL));
    CHECK(pthread_join(staff, NULL));
    CHECK(pthread_join(monitor, NULL));
    log_msg("MAIN", "All three threads have ended");

    problems = print_summary();

    CHECK(pthread_cond_destroy(&monitor_wakeup));
    CHECK(pthread_cond_destroy(&not_empty));
    CHECK(pthread_cond_destroy(&not_full));
    CHECK(pthread_mutex_destroy(&log_lock));
    CHECK(pthread_mutex_destroy(&library_lock));
    printf("  Mutexes and condition variables destroyed. Program finished.\n");
    return problems ? EXIT_FAILURE : EXIT_SUCCESS;
}

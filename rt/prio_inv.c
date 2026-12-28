/* prio_inv.c - priority inversion and inheritance, measured
 *   sudo ./prio_inv none   normal mutex          -> H waits while M runs (inversion)
 *   sudo ./prio_inv pi     PTHREAD_PRIO_INHERIT  -> L is boosted, H waits only for L
 * All threads are SCHED_FIFO and pinned to ONE CPU (default 2), so priorities decide
 * who runs.  L=10 (holds the lock 50 ms of CPU), M=20 (spins 500 ms, no lock),
 * H=30 (needs the lock), main=40 (only starts the others).  Needs root (SCHED_FIFO).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>

static pthread_mutex_t lock;
static struct timespec t0;
static int cpu = 2;

static double now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - t0.tv_sec) * 1e3 + (t.tv_nsec - t0.tv_nsec) / 1e6;
}

static void burn_cpu_ms(double ms)              /* spin for 'ms' of THIS thread's CPU time */
{
    struct timespec s, n;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &s);
    do clock_gettime(CLOCK_THREAD_CPUTIME_ID, &n);
    while ((n.tv_sec - s.tv_sec) * 1e3 + (n.tv_nsec - s.tv_nsec) / 1e6 < ms);
}

static int cur_prio(void)                       /* effective priority, as the kernel sees it */
{
    char p[64], line[256]; int prio = -1;
    snprintf(p, sizeof p, "/proc/self/task/%ld/stat", (long)syscall(SYS_gettid));
    FILE *f = fopen(p, "r");
    if (f && fgets(line, sizeof line, f)) {
        char *s = strrchr(line, ')');           /* field 18 = prio (kernel: -1 - rt_priority) */
        int k = 0; for (char *tok = strtok(s + 2, " "); tok; tok = strtok(NULL, " "))
            if (++k == 16) { prio = atoi(tok); break; }
    }
    if (f) fclose(f);
    return prio < 0 ? -prio - 1 : 0;            /* -11 -> RT 10, -31 -> RT 30 */
}

static void *L(void *a)
{
    (void)a;
    pthread_mutex_lock(&lock);
    printf("[%7.1f ms] L (prio 10): took the lock, starting 50 ms of work\n", now_ms());
    burn_cpu_ms(25);
    printf("[%7.1f ms] L: half way, running at RT prio %d\n", now_ms(), cur_prio());
    burn_cpu_ms(25);
    printf("[%7.1f ms] L: unlock\n", now_ms());
    pthread_mutex_unlock(&lock);
    return NULL;
}

static void *M(void *a)
{
    (void)a;
    printf("[%7.1f ms] M (prio 20): start, 500 ms of CPU, no lock needed\n", now_ms());
    burn_cpu_ms(500);
    printf("[%7.1f ms] M: done\n", now_ms());
    return NULL;
}

static void *H(void *a)
{
    (void)a;
    double s = now_ms();
    printf("[%7.1f ms] H (prio 30): wants the lock\n", s);
    pthread_mutex_lock(&lock);
    double w = now_ms() - s;
    printf("[%7.1f ms] H: GOT the lock after waiting %.1f ms\n", now_ms(), w);
    pthread_mutex_unlock(&lock);
    return (void *)(long)(w * 10);
}

static pthread_t start(void *(*fn)(void *), int prio)
{
    pthread_attr_t at; struct sched_param sp = { .sched_priority = prio };
    cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(cpu, &cs);
    pthread_attr_init(&at);
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_FIFO);
    pthread_attr_setschedparam(&at, &sp);
    pthread_attr_setaffinity_np(&at, sizeof cs, &cs);
    pthread_t t;
    if (pthread_create(&t, &at, fn, NULL)) { perror("pthread_create (run with sudo)"); exit(1); }
    return t;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    int pi = argc > 1 && !strcmp(argv[1], "pi");
    if (argc < 2 || (!pi && strcmp(argv[1], "none"))) { fprintf(stderr, "usage: sudo %s none|pi [cpu]\n", argv[0]); return 1; }
    if (argc > 2) cpu = atoi(argv[2]);

    pthread_mutexattr_t ma; pthread_mutexattr_init(&ma);
    if (pi) pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&lock, &ma);

    struct sched_param sp = { .sched_priority = 40 };           /* main above everyone */
    cpu_set_t cs; CPU_ZERO(&cs); CPU_SET(cpu, &cs);
    if (sched_setaffinity(0, sizeof cs, &cs) || sched_setscheduler(0, SCHED_FIFO, &sp)) {
        perror("sched_setscheduler (run with sudo)"); return 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    printf("mutex protocol: %s, all threads on CPU%d\n", pi ? "PTHREAD_PRIO_INHERIT" : "none (normal mutex)", cpu);

    pthread_t tl = start(L, 10);
    usleep(10000);                      /* L has the lock and is working */
    pthread_t th = start(H, 30);        /* H preempts L and blocks on the lock */
    usleep(2000);
    pthread_t tm = start(M, 20);        /* M arrives while H is blocked */

    void *w; pthread_join(th, &w); pthread_join(tl, NULL); pthread_join(tm, NULL);
    printf("RESULT %s: H waited %.1f ms for a 50 ms critical section\n",
           pi ? "pi  " : "none", (long)w / 10.0);
    return 0;
}

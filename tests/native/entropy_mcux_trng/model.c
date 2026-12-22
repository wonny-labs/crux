/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Two callers of the TRNG driver on a modelled single core with priority preemption.
 *
 * Thread A (low priority) calls the driver. At its n-th TRNG register access, thread B (high
 * priority) becomes ready and preempts it, then makes its own driver call. Every n from the first
 * access to one past the last is run, except in the failed-read scenario, where B runs after A.
 * The k_mutex model blocks B while A holds the lock and hands
 * the lock to B at A's unlock, as Zephyr's k_mutex does. The entropy API requires the driver call
 * to be thread safe (include/zephyr/drivers/entropy.h), so B must make no TRNG register access
 * between two register accesses of A's one driver call. Each schedule must also return the expected
 * status to both callers and leave no lock held.
 *
 * Pthreads only carry the two call stacks: one global lock and a "running" token let exactly one
 * model thread run at a time, so every schedule is deterministic.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>

#include "fsl_trng.h"

extern const struct device model_trng_device;
extern int (*const model_trng_init)(const struct device *dev);
extern int (*const model_trng_pm_action)(const struct device *dev, enum pm_device_action action);

enum { NONE = 0, THREAD_A = 1, THREAD_B = 2 };

/* Scheduler */

static pthread_mutex_t cpu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t turn = PTHREAD_COND_INITIALIZER;
static int running;
static bool finished[3];
static _Thread_local int self;

static int preempt_at;
static int a_accesses;
static bool b_started;
static int locks_held;

/* The order of all register accesses in one schedule, to find a B access between two of A's. */
#define MAX_ACCESSES 4096
static int sequence;
static int a_first;
static int a_last;
static int b_sequence[MAX_ACCESSES];
static int b_accesses;

static void switch_to(int next)
{
    running = next;
    pthread_cond_broadcast(&turn);
    while (running != self) {
        pthread_cond_wait(&turn, &cpu);
    }
}

static void stop(const char *message)
{
    printf("FAIL: %s\n", message);
    fflush(stdout);
    exit(1);
}

/* Every register access is a point where B can preempt A, just before the access. */
static void access_point(void)
{
    if (self == THREAD_A) {
        a_accesses++;
        if (!b_started && a_accesses == preempt_at) {
            b_started = true;
            switch_to(THREAD_B);
        }
        if (a_first < 0) {
            a_first = sequence;
        }
        a_last = sequence;
    } else if (self == THREAD_B) {
        if (b_accesses == MAX_ACCESSES) {
            stop("too many register accesses by B");
        }
        b_sequence[b_accesses++] = sequence;
    }
    sequence++;
}

/* Whether B made a register access between two register accesses of A's one driver call. */
static bool b_interleaved(void)
{
    for (int i = 0; i < b_accesses; i++) {
        if (b_sequence[i] > a_first && b_sequence[i] < a_last) {
            return true;
        }
    }
    return false;
}

int k_mutex_lock(struct k_mutex *mutex, k_timeout_t timeout)
{
    (void)timeout;
    if (mutex->owner == NONE) {
        mutex->owner = self;
        mutex->lock_count = 1;
        locks_held++;
        return 0;
    }
    if (mutex->owner == self) {
        mutex->lock_count++;
        return 0;
    }
    int other = self == THREAD_A ? THREAD_B : THREAD_A;

    if (finished[other]) {
        stop("a caller blocks on a mutex that a finished caller still holds");
    }
    mutex->waiter = self;
    switch_to(other);
    if (mutex->owner != self) {
        stop("a blocked caller resumed without the mutex");
    }
    return 0;
}

int k_mutex_unlock(struct k_mutex *mutex)
{
    if (mutex->owner != self || mutex->lock_count == 0U) {
        stop("a mutex was unlocked by a thread that does not hold it");
    }
    if (--mutex->lock_count > 0U) {
        return 0;
    }
    mutex->owner = NONE;
    locks_held--;
    if (mutex->waiter != NONE) {
        int waiter = mutex->waiter;

        mutex->waiter = NONE;
        mutex->owner = waiter;
        mutex->lock_count = 1;
        locks_held++;
        /* B has the higher priority, so it runs as soon as it gets the mutex. */
        if (waiter == THREAD_B) {
            switch_to(THREAD_B);
        }
    }
    return 0;
}

/* TRNG registers */
/*
 * From the HAL's register description (fsl_trng.c, TRNG_ENT): ENT0 to ENT15 hold one 512-bit value
 * while MCTL[ENT_VAL] is 1; reading ENT15 clears it and starts the next. A new value becomes valid
 * after two further ENT_VAL polls. In error mode MCTL[ERR] stays set. The model records the order
 * of register accesses; it does not model the register contents outside a valid value.
 */
static uint32_t entropy[16];
static uint32_t generation;
static bool valid;
static int polls_to_valid;
static bool error_mode;

static void generate(void)
{
    generation++;
    for (uint32_t i = 0; i < 16U; i++) {
        entropy[i] = 0xA5000000U | (generation << 8) | (i + 1U);
    }
    valid = true;
}

static void restart(void)
{
    valid = false;
    polls_to_valid = 2;
}

uint32_t model_mctl_ent_val(void)
{
    access_point();
    if (!valid && --polls_to_valid <= 0) {
        generate();
    }
    return valid ? 1U : 0U;
}

uint32_t model_mctl_err(void)
{
    access_point();
    return error_mode ? 1U : 0U;
}

void model_mctl_write_err(uint32_t value)
{
    (void)value;
    access_point();
}

uint32_t model_ent_read(uint32_t index)
{
    access_point();
    if (!valid || index >= 16U) {
        return 0;
    }
    uint32_t value = entropy[index];

    if (index == 15U) {
        restart();
    }
    return value;
}

status_t TRNG_GetDefaultConfig(trng_config_t *userConfig)
{
    memset(userConfig, 0, sizeof(*userConfig));
    return kStatus_Success;
}

/*
 * The HAL's TRNG_Init() writes many registers between entering and leaving programming mode; the
 * model keeps those two accesses. The value is not valid in programming mode. On a single core a
 * reader that preempts it would poll until the initialising thread runs again; the model ends
 * programming mode after eight polls instead, so that a schedule without a lock ends and is
 * counted.
 */
status_t TRNG_Init(TRNG_Type *base, const trng_config_t *userConfig)
{
    (void)base;
    (void)userConfig;
    access_point();
    valid = false;
    polls_to_valid = 8;
    access_point();
    restart();
    return kStatus_Success;
}

/* Scenarios */

enum call_kind { CALL_GET, CALL_TURN_ON };

struct call {
    enum call_kind kind;
    uint16_t length;
    size_t offset;
    bool fails;
    int expected;
    int status;
    _Alignas(4) uint8_t buffer[256];
};

struct scenario {
    const char *name;
    struct call a;
    struct call b;
    bool preempt;
};

static struct scenario *current;

static void make_call(struct call *call)
{
    error_mode = call->fails;
    if (call->kind == CALL_GET) {
        const struct entropy_driver_api *api = model_trng_device.api;

        call->status =
            api->get_entropy(&model_trng_device, call->buffer + call->offset, call->length);
    } else {
        call->status = model_trng_pm_action(&model_trng_device, PM_DEVICE_ACTION_TURN_ON);
    }
    error_mode = false;
}

static void *thread_a(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&cpu);
    self = THREAD_A;
    while (running != THREAD_A) {
        pthread_cond_wait(&turn, &cpu);
    }
    make_call(&current->a);
    finished[THREAD_A] = true;
    if (!b_started) {
        b_started = true;
        running = THREAD_B;
    } else if (!finished[THREAD_B]) {
        stop("thread B neither finished nor holds the CPU after A's call");
    } else {
        running = NONE;
    }
    pthread_cond_broadcast(&turn);
    pthread_mutex_unlock(&cpu);
    return NULL;
}

static void *thread_b(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&cpu);
    self = THREAD_B;
    while (running != THREAD_B) {
        pthread_cond_wait(&turn, &cpu);
    }
    make_call(&current->b);
    finished[THREAD_B] = true;
    running = finished[THREAD_A] ? NONE : THREAD_A;
    pthread_cond_broadcast(&turn);
    pthread_mutex_unlock(&cpu);
    return NULL;
}

static void run_schedule(struct scenario *scenario, int at)
{
    pthread_t a;
    pthread_t b;

    current = scenario;
    preempt_at = at;
    a_accesses = 0;
    b_started = false;
    sequence = 0;
    a_first = -1;
    a_last = -1;
    b_accesses = 0;
    finished[THREAD_A] = false;
    finished[THREAD_B] = false;
    generation = 0;
    generate();
    error_mode = false;

    pthread_mutex_lock(&cpu);
    self = NONE;
    running = NONE;
    if (pthread_create(&a, NULL, thread_a, NULL) != 0) {
        stop("cannot start model thread A");
    }
    if (pthread_create(&b, NULL, thread_b, NULL) != 0) {
        stop("cannot start model thread B");
    }
    switch_to(THREAD_A);
    pthread_mutex_unlock(&cpu);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
}

static int run_scenario(struct scenario *scenario)
{
    int interleaved = 0;
    int wrong_status = 0;
    int lock_left = 0;
    int first = -1;

    /* A's own access count, with B run after it. */
    run_schedule(scenario, INT_MAX);
    int total = a_accesses;
    int last = scenario->preempt ? total + 1 : INT_MAX;
    int schedules = 0;

    for (int at = scenario->preempt ? 1 : INT_MAX;; at++) {
        run_schedule(scenario, at);
        schedules++;
        bool failed = false;

        if (b_interleaved()) {
            interleaved++;
            failed = true;
        }
        if (scenario->a.status != scenario->a.expected ||
            scenario->b.status != scenario->b.expected) {
            wrong_status++;
            failed = true;
        }
        if (locks_held != 0) {
            lock_left++;
            failed = true;
        }
        if (failed && first < 0) {
            first = at;
        }
        if (at >= last) {
            break;
        }
    }
    printf("%s: %d schedules over %d accesses of A; B accessed the TRNG between A's accesses: %d; "
           "wrong status: %d; lock left held: %d",
           scenario->name, schedules, total, interleaved, wrong_status, lock_left);
    if (first >= 0) {
        printf("; first at access %d", first);
    }
    printf("\n");
    return interleaved + wrong_status + lock_left;
}

int main(void)
{
    static struct scenario scenarios[] = {
        {.name = "aligned read against aligned read",
         .a = {.kind = CALL_GET, .length = 52},
         .b = {.kind = CALL_GET, .length = 52},
         .preempt = true},
        {.name = "multi-block read against short read",
         .a = {.kind = CALL_GET, .length = 132},
         .b = {.kind = CALL_GET, .length = 16},
         .preempt = true},
        {.name = "unaligned read with a tail against aligned read",
         .a = {.kind = CALL_GET, .length = 10, .offset = 1},
         .b = {.kind = CALL_GET, .length = 52},
         .preempt = true},
        {.name = "read against power-management turn-on",
         .a = {.kind = CALL_GET, .length = 52},
         .b = {.kind = CALL_TURN_ON},
         .preempt = true},
        {.name = "turn-on against read",
         .a = {.kind = CALL_TURN_ON},
         .b = {.kind = CALL_GET, .length = 52},
         .preempt = true},
        {.name = "failed read, then a read",
         .a = {.kind = CALL_GET, .length = 52, .fails = true, .expected = -EIO},
         .b = {.kind = CALL_GET, .length = 52},
         .preempt = false},
    };
    int failures = 0;

    if (model_trng_init(&model_trng_device) != 0) {
        stop("the driver's init function failed");
    }
    for (size_t i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); i++) {
        failures += run_scenario(&scenarios[i]);
    }
    if (failures != 0) {
        printf("FAIL: %d schedules broke the driver's thread safety\n", failures);
        return 1;
    }
    printf("PASS\n");
    return 0;
}

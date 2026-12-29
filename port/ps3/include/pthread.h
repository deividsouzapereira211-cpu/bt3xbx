#ifndef PS3_PTHREAD_SHIM_H
#define PS3_PTHREAD_SHIM_H

#include <string.h>
#include <sys/mutex.h>
#include <sys/cond.h>
#include <sys/thread.h>

typedef struct { sys_lwmutex_t mtx; int init; } pthread_mutex_t;
typedef struct { sys_lwcond_t cond; int init; } pthread_cond_t;
typedef struct { volatile int done; } pthread_once_t;
typedef int pthread_mutexattr_t;
typedef int pthread_condattr_t;
typedef int pthread_attr_t;
typedef sys_ppu_thread_t pthread_t;

#define PTHREAD_MUTEX_INITIALIZER { {0}, 0 }
#define PTHREAD_COND_INITIALIZER  { {0}, 0 }
#define PTHREAD_ONCE_INIT         { 0 }

static inline int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) {
    sys_lwmutex_attr_t attr;
    (void)a;
    memset(&attr, 0, sizeof(attr));
    attr.attr_protocol = SYS_LWMUTEX_ATTR_PROTOCOL;
    attr.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE;
    m->init = 1;
    return sysLwMutexCreate(&m->mtx, &attr);
}
static inline int pthread_mutex_lock(pthread_mutex_t *m) {
    if (!m->init) pthread_mutex_init(m, NULL);
    return sysLwMutexLock(&m->mtx, 0);
}
static inline int pthread_mutex_unlock(pthread_mutex_t *m) { return sysLwMutexUnlock(&m->mtx); }
static inline int pthread_mutex_destroy(pthread_mutex_t *m) {
    if (m->init) { m->init = 0; return sysLwMutexDestroy(&m->mtx); }
    return 0;
}

static inline int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
    sys_lwcond_attr_t attr;
    (void)a;
    memset(&attr, 0, sizeof(attr));
    c->init = 1;
    return sysLwCondCreate(&c->cond, NULL, &attr);
}
static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    if (!m->init) pthread_mutex_init(m, NULL);
    if (!c->init) {
        sys_lwcond_attr_t attr;
        memset(&attr, 0, sizeof(attr));
        c->init = 1;
        sysLwCondCreate(&c->cond, &m->mtx, &attr);
    }
    return sysLwCondWait(&c->cond, 0);
}
static inline int pthread_cond_signal(pthread_cond_t *c) { return c->init ? sysLwCondSignal(&c->cond) : 0; }
static inline int pthread_cond_broadcast(pthread_cond_t *c) { return c->init ? sysLwCondSignalAll(&c->cond) : 0; }
static inline int pthread_cond_destroy(pthread_cond_t *c) {
    if (c->init) { c->init = 0; return sysLwCondDestroy(&c->cond); }
    return 0;
}

static inline int pthread_once(pthread_once_t *once, void (*fn)(void)) {
    if (__sync_lock_test_and_set(&once->done, 1) == 0) fn();
    return 0;
}

typedef struct { void *(*fn)(void *); void *arg; } ps3_thr_wrap_t;
static inline void ps3_thr_entry(void *p) {
    ps3_thr_wrap_t w = *(ps3_thr_wrap_t *)p;
    free(p);
    w.fn(w.arg);
    sysThreadExit(0);
}
static inline int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
    ps3_thr_wrap_t *w = (ps3_thr_wrap_t *)malloc(sizeof(ps3_thr_wrap_t));
    (void)a;
    w->fn = fn; w->arg = arg;
    return sysThreadCreate(t, ps3_thr_entry, w, 1001, 0x40000, THREAD_JOINABLE, "bt3_worker");
}
static inline int pthread_join(pthread_t t, void **ret) {
    u64 retval = 0;
    int r = sysThreadJoin(t, &retval);
    if (ret) *ret = (void *)(uintptr_t)retval;
    return r;
}

#endif

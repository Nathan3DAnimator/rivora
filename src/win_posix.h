// (lote 3, Linux) The few Win32 names the MCP server, its stdio bridge and the like use, over POSIX: sockets
// (Winsock's names), a thread, a manual-reset event, a lock, the interlocked operations, Sleep. Included instead of
// <winsock2.h> / <windows.h> where _WIN32 is not defined: the Windows code stays as it is.
#pragma once
#ifndef _WIN32
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define closesocket close
typedef struct WSADATA { int unused; } WSADATA;
static inline int WSAStartup(int version, WSADATA* d) {
    (void)version, (void)d;
    signal(SIGPIPE, SIG_IGN); // (a client gone: send fails with EPIPE, the process lives on)
    return 0;
}
static inline int WSACleanup(void) { return 0; }
#define MAKEWORD(a, b) ((int)((a) | ((b) << 8)))
#define WSAGetLastError() errno
#define WSAEADDRINUSE EADDRINUSE
typedef unsigned short u_short;
typedef uint32_t DWORD;
typedef int BOOL;
typedef long LONG;
typedef void* LPVOID;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define WINAPI
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define INFINITE 0xFFFFFFFFu
#define Sleep(ms) usleep((useconds_t)(ms) * 1000u)

typedef struct CRITICAL_SECTION { pthread_mutex_t m; } CRITICAL_SECTION;
#define InitializeCriticalSection(cs) pthread_mutex_init(&(cs)->m, NULL)
#define DeleteCriticalSection(cs) pthread_mutex_destroy(&(cs)->m)
#define EnterCriticalSection(cs) pthread_mutex_lock(&(cs)->m)
#define LeaveCriticalSection(cs) pthread_mutex_unlock(&(cs)->m)
#define InterlockedExchange(p, v) __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)
#define InterlockedIncrement(p) __atomic_add_fetch((p), 1, __ATOMIC_SEQ_CST)
#define InterlockedDecrement(p) __atomic_sub_fetch((p), 1, __ATOMIC_SEQ_CST)

// A HANDLE: an event (manual reset) or a thread; freed when its last holder lets go (a thread holds its own)
typedef struct WpHandle {
    int thread;
    int refs;
    pthread_mutex_t m;
    pthread_cond_t c;
    bool signaled; // (an event set; a thread ended)
    pthread_t t;
    DWORD (*fn)(LPVOID);
    LPVOID arg;
} WpHandle;
typedef WpHandle* HANDLE;

static inline HANDLE wp_new(int thread) {
    HANDLE h = (HANDLE)calloc(1, sizeof *h);
    if (!h) return NULL;
    h->thread = thread, h->refs = 1;
    pthread_mutex_init(&h->m, NULL);
    pthread_cond_init(&h->c, NULL);
    return h;
}
static inline void wp_release(HANDLE h) {
    if (h && __atomic_sub_fetch(&h->refs, 1, __ATOMIC_SEQ_CST) == 0) {
        pthread_mutex_destroy(&h->m), pthread_cond_destroy(&h->c);
        free(h);
    }
}
static inline void wp_signal(HANDLE h) {
    pthread_mutex_lock(&h->m);
    h->signaled = true;
    pthread_cond_broadcast(&h->c);
    pthread_mutex_unlock(&h->m);
}
static inline HANDLE CreateEventW(void* attr, BOOL manual, BOOL initial, const void* name) {
    (void)attr, (void)manual, (void)name;
    HANDLE h = wp_new(0);
    if (h) h->signaled = initial != 0;
    return h;
}
static inline BOOL SetEvent(HANDLE h) {
    if (!h) return FALSE;
    wp_signal(h);
    return TRUE;
}
static void* wp_thread_main(void* p) {
    HANDLE h = (HANDLE)p;
    h->fn(h->arg);
    wp_signal(h);
    wp_release(h); // (the thread's own hold)
    return NULL;
}
static inline HANDLE CreateThread(void* attr, size_t stack, DWORD (*fn)(LPVOID), LPVOID arg, DWORD flags, DWORD* id) {
    (void)attr, (void)stack, (void)flags, (void)id;
    HANDLE h = wp_new(1);
    if (!h) return NULL;
    h->fn = fn, h->arg = arg, h->refs = 2; // (the caller's and the thread's)
    if (pthread_create(&h->t, NULL, wp_thread_main, h)) {
        free(h);
        return NULL;
    }
    pthread_detach(h->t); // (waited for by its signal: WaitForSingleObject)
    return h;
}
static inline DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    if (!h) return WAIT_TIMEOUT;
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000u, until.tv_nsec += (long)(ms % 1000u) * 1000000L;
    if (until.tv_nsec >= 1000000000L) until.tv_sec++, until.tv_nsec -= 1000000000L;
    pthread_mutex_lock(&h->m);
    while (!h->signaled)
        if (ms == INFINITE ? pthread_cond_wait(&h->c, &h->m) != 0 : pthread_cond_timedwait(&h->c, &h->m, &until) != 0) break;
    bool ok = h->signaled;
    pthread_mutex_unlock(&h->m);
    return ok ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}
static inline BOOL CloseHandle(HANDLE h) {
    wp_release(h);
    return TRUE;
}
static inline DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
static inline DWORD GetCurrentThreadId(void) { return (DWORD)(uintptr_t)pthread_self(); }
static inline DWORD GetTickCount(void) { // (ms since some start: a monotonic clock)
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (DWORD)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u);
}
#define SD_BOTH SHUT_RDWR
#endif

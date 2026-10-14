/* Portable host OS surface for the BOX3 simulator.
   On Windows this is a thin wrap around Win32; on Linux it provides the same
   names with pthreads / POSIX so the host_*.c files stay mostly shared. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <direct.h>

#define HOST_PATH_SEP_STR "\\"
#define host_strcasecmp _stricmp
#define host_strncasecmp _strnicmp
#define host_fseek64 _fseeki64
#define host_ftell64 _ftelli64
/* MSVC has no POSIX strtok_r; strtok_s has the same (str, delim, saveptr) call
   shape, so the host sources call the reentrant tokenizer through this name. */
#define host_strtok_r(str, delim, save) strtok_s((str), (delim), (save))
#define host_aligned_alloc(align, size) _aligned_malloc((size), (align))
#define host_aligned_free(ptr) _aligned_free(ptr)

#else /* ---- POSIX / Linux ------------------------------------------------ */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MAX_PATH
#define MAX_PATH 4096
#endif

#define HOST_PATH_SEP_STR "/"

typedef int32_t LONG;
typedef uint32_t DWORD;
typedef void *HANDLE;
typedef void *LPVOID;
typedef int BOOL;

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define WINAPI
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)

/* ---- atomics (Interlocked*) ------------------------------------------- */

static inline LONG InterlockedExchange(volatile LONG *target, LONG value)
{
    return __atomic_exchange_n(target, value, __ATOMIC_SEQ_CST);
}

static inline LONG InterlockedCompareExchange(volatile LONG *destination, LONG exchange, LONG comparand)
{
    LONG expected = comparand;
    __atomic_compare_exchange_n(destination, &expected, exchange, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}

static inline LONG InterlockedIncrement(volatile LONG *addend)
{
    return __atomic_add_fetch(addend, (LONG)1, __ATOMIC_SEQ_CST);
}

static inline LONG InterlockedExchangeAdd(volatile LONG *addend, LONG value)
{
    return __atomic_fetch_add(addend, value, __ATOMIC_SEQ_CST);
}

/* ---- critical section ------------------------------------------------- */

typedef pthread_mutex_t CRITICAL_SECTION;

static inline void InitializeCriticalSection(CRITICAL_SECTION *cs)
{
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(cs, &attr);
    pthread_mutexattr_destroy(&attr);
}

static inline void EnterCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_lock(cs); }
static inline void LeaveCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_unlock(cs); }
static inline void DeleteCriticalSection(CRITICAL_SECTION *cs) { pthread_mutex_destroy(cs); }

/* ---- sleep / yield / time --------------------------------------------- */

static inline void Sleep(DWORD ms)
{
    if (ms == 0) {
        sched_yield();
        return;
    }
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000);
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {
    }
}

static inline void YieldProcessor(void) { sched_yield(); }

typedef struct {
    int64_t QuadPart;
} LARGE_INTEGER;

static inline int QueryPerformanceFrequency(LARGE_INTEGER *freq)
{
    freq->QuadPart = 1000000; /* microseconds */
    return 1;
}

static inline int QueryPerformanceCounter(LARGE_INTEGER *now)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    now->QuadPart = (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    return 1;
}

static inline DWORD GetTickCount(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD)((uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull);
}

static inline uint64_t GetTickCount64(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

/* ---- threads ---------------------------------------------------------- */

typedef DWORD (*host_thread_fn)(LPVOID);

typedef struct {
    host_thread_fn fn;
    LPVOID arg;
} host_thread_start_t;

static inline void *host_thread_trampoline(void *param)
{
    host_thread_start_t start = *(host_thread_start_t *)param;
    free(param);
    start.fn(start.arg);
    return NULL;
}

static inline HANDLE CreateThread(void *attr, size_t stack, host_thread_fn fn, LPVOID arg, DWORD flags,
                                  DWORD *tid)
{
    (void)attr;
    (void)flags;
    (void)tid;
    host_thread_start_t *start = (host_thread_start_t *)malloc(sizeof(*start));
    if (!start) return NULL;
    start->fn = fn;
    start->arg = arg;
    pthread_t *thread = (pthread_t *)malloc(sizeof(*thread));
    if (!thread) {
        free(start);
        return NULL;
    }
    pthread_attr_t pattr;
    pthread_attr_init(&pattr);
    if (stack > 0) {
        size_t want = stack;
        if (want < 262144u) want = 262144u;
        pthread_attr_setstacksize(&pattr, want);
    }
    if (pthread_create(thread, &pattr, host_thread_trampoline, start) != 0) {
        pthread_attr_destroy(&pattr);
        free(start);
        free(thread);
        return NULL;
    }
    pthread_attr_destroy(&pattr);
    pthread_detach(*thread); /* matches the Windows callers that CloseHandle immediately */
    /* Keep the pthread_t pointer as the HANDLE so Wait/Close can still work if needed. */
    return (HANDLE)thread;
}

static inline DWORD WaitForSingleObject(HANDLE handle, DWORD ms)
{
    (void)handle;
    (void)ms;
    return 0; /* detached threads: stop flag is the real join */
}

static inline int CloseHandle(HANDLE handle)
{
    free(handle);
    return 1;
}

/* ---- files / paths ---------------------------------------------------- */

static inline int DeleteFileA(const char *path) { return unlink(path) == 0; }

#ifndef MOVEFILE_REPLACE_EXISTING
#define MOVEFILE_REPLACE_EXISTING 1
#endif

static inline int MoveFileExA(const char *src, const char *dst, DWORD flags)
{
    (void)flags;
    return rename(src, dst) == 0;
}

static inline DWORD GetLastError(void) { return (DWORD)errno; }

#ifndef FILE_ATTRIBUTE_DIRECTORY
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#endif
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

static inline DWORD GetFileAttributesA(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
}

typedef struct {
    DWORD dwFileAttributes;
    DWORD nFileSizeLow;
    char cFileName[256];
    DIR *dir;
    char dirpath[MAX_PATH];
} WIN32_FIND_DATAA;

static inline int host_match_star(const char *name)
{
    /* Patterns used by the simulator are always ".../*" — accept every non-dot entry. */
    (void)name;
    return 1;
}

static inline HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *out)
{
    if (!pattern || !out) return INVALID_HANDLE_VALUE;
    char dirpath[MAX_PATH];
    snprintf(dirpath, sizeof(dirpath), "%s", pattern);
    char *star = strrchr(dirpath, '/');
    char *star2 = strrchr(dirpath, '\\');
    if (star2 && (!star || star2 > star)) star = star2;
    if (!star || star[1] != '*') return INVALID_HANDLE_VALUE;
    *star = '\0';
    if (dirpath[0] == '\0') {
        snprintf(dirpath, sizeof(dirpath), ".");
    }

    DIR *dir = opendir(dirpath);
    if (!dir) return INVALID_HANDLE_VALUE;

    memset(out, 0, sizeof(*out));
    out->dir = dir;
    snprintf(out->dirpath, sizeof(out->dirpath), "%s", dirpath);

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (!host_match_star(ent->d_name)) continue;
        snprintf(out->cFileName, sizeof(out->cFileName), "%s", ent->d_name);
        char full[MAX_PATH];
        snprintf(full, sizeof(full), "%s/%s", dirpath, ent->d_name);
        struct stat st;
        if (stat(full, &st) == 0) {
            out->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
            out->nFileSizeLow = (DWORD)st.st_size;
        }
        return (HANDLE)out;
    }
    closedir(dir);
    out->dir = NULL;
    return INVALID_HANDLE_VALUE;
}

static inline int FindNextFileA(HANDLE handle, WIN32_FIND_DATAA *out)
{
    WIN32_FIND_DATAA *state = (WIN32_FIND_DATAA *)handle;
    if (!state || !state->dir) return 0;
    struct dirent *ent;
    while ((ent = readdir(state->dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        snprintf(out->cFileName, sizeof(out->cFileName), "%s", ent->d_name);
        char full[MAX_PATH];
        snprintf(full, sizeof(full), "%s/%s", state->dirpath, ent->d_name);
        struct stat st;
        if (stat(full, &st) == 0) {
            out->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0;
            out->nFileSizeLow = (DWORD)st.st_size;
        } else {
            out->dwFileAttributes = 0;
            out->nFileSizeLow = 0;
        }
        return 1;
    }
    return 0;
}

static inline int FindClose(HANDLE handle)
{
    WIN32_FIND_DATAA *state = (WIN32_FIND_DATAA *)handle;
    if (state && state->dir) {
        closedir(state->dir);
        state->dir = NULL;
    }
    return 1;
}

static inline DWORD GetModuleFileNameA(void *module, char *buf, DWORD size)
{
    (void)module;
    ssize_t n = readlink("/proc/self/exe", buf, size > 0 ? size - 1 : 0);
    if (n < 0) {
        if (size > 0) buf[0] = '\0';
        return 0;
    }
    buf[n] = '\0';
    return (DWORD)n;
}

#define host_strcasecmp strcasecmp
#define host_strncasecmp strncasecmp
#define host_strtok_r(str, delim, save) strtok_r((str), (delim), (save))
#define host_fseek64 fseeko
#define host_ftell64 ftello

static inline void *host_aligned_alloc(size_t align, size_t size)
{
    void *ptr = NULL;
    if (posix_memalign(&ptr, align < sizeof(void *) ? sizeof(void *) : align, size) != 0) return NULL;
    return ptr;
}
#define host_aligned_free(ptr) free(ptr)

/* Windows-only stubs used by sim_main.c */
static inline void timeBeginPeriod(unsigned u) { (void)u; }
static inline void timeEndPeriod(unsigned u) { (void)u; }

#endif /* !_WIN32 */

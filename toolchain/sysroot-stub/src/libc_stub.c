/*
 * Project Tsukasa - Standalone Stub C Library for Cross-Toolchain Bootstrap
 *
 * Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
 *
 * Project Tsukasa was created and is maintained by frosty (@enafrosty).
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. See the top-level LICENSE file.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */

#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <langinfo.h>
#include <limits.h>
#include <link.h>
#include <locale.h>
#include <nl_types.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <uchar.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

static int g_stub_errno = 0;
static FILE g_stdin_f  = { 0, 0, _IOLBF, 0, 0 };
static FILE g_stdout_f = { 1, 0, _IOLBF, 0, 0 };
static FILE g_stderr_f = { 2, 0, _IONBF, 0, 0 };

FILE *stdin  = &g_stdin_f;
FILE *stdout = &g_stdout_f;
FILE *stderr = &g_stderr_f;

char **environ = NULL;
char *optarg = NULL;
int optind = 1;
int opterr = 1;
int optopt = 0;

static long tsk_syscall1(long num, long a1)
{
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret) : "a"(num), "D"(a1) : "rcx", "r11", "memory");
    return ret;
}

__attribute__((weak)) extern void (*__preinit_array_start[])(void);
__attribute__((weak)) extern void (*__preinit_array_end[])(void);
__attribute__((weak)) extern void (*__init_array_start[])(void);
__attribute__((weak)) extern void (*__init_array_end[])(void);
__attribute__((weak)) extern void (*__fini_array_start[])(void);
__attribute__((weak)) extern void (*__fini_array_end[])(void);

typedef void (*atexit_fn_t)(void);
static atexit_fn_t g_atexit_fns[64];
static int g_atexit_count = 0;

int *__errno_location(void)
{
    return &g_stub_errno;
}

void __assert_fail(const char *expr, const char *file, int line, const char *func)
{
    (void)expr;
    (void)file;
    (void)line;
    (void)func;
    abort();
}

int atexit(void (*func)(void))
{
    if (!func || g_atexit_count >= 64)
        return -1;
    g_atexit_fns[g_atexit_count++] = func;
    return 0;
}

int at_quick_exit(void (*func)(void))
{
    return atexit(func);
}

int __cxa_atexit(void (*func)(void *), void *arg, void *dso_handle)
{
    (void)func;
    (void)arg;
    (void)dso_handle;
    return 0;
}

void __cxa_finalize(void *dso_handle)
{
    (void)dso_handle;
}

void __stack_chk_fail(void)
{
    abort();
}

uintptr_t __stack_chk_guard = 0x595e9fbd94fda766UL;

_Noreturn void _exit(int status)
{
    tsk_syscall1(231, status);
    tsk_syscall1(60, status);
    for (;;) {
        __asm__ volatile ("hlt");
    }
}

_Noreturn void _Exit(int status)
{
    _exit(status);
}

_Noreturn void exit(int status)
{
    while (g_atexit_count > 0) {
        g_atexit_fns[--g_atexit_count]();
    }
    _exit(status);
}

_Noreturn void quick_exit(int status)
{
    _exit(status);
}

_Noreturn void abort(void)
{
    _exit(134);
}

int __libc_start_main(
    int (*main_fn)(int, char **, char **),
    int argc,
    char **argv,
    void (*init_fn)(void),
    void (*fini_fn)(void),
    void (*rtld_fini)(void),
    void *stack_end)
{
    (void)rtld_fini;
    (void)stack_end;

    if (argv) {
        char **p = argv;
        while (*p)
            p++;
        environ = p + 1;
    }

    if (__preinit_array_start && __preinit_array_end) {
        for (void (**fn)(void) = __preinit_array_start; fn < __preinit_array_end; fn++) {
            if (*fn)
                (*fn)();
        }
    }

    if (init_fn)
        init_fn();

    if (__init_array_start && __init_array_end) {
        for (void (**fn)(void) = __init_array_start; fn < __init_array_end; fn++) {
            if (*fn)
                (*fn)();
        }
    }

    int rc = main_fn(argc, argv, environ);

    if (__fini_array_start && __fini_array_end) {
        for (void (**fn)(void) = __fini_array_end; fn > __fini_array_start; ) {
            --fn;
            if (*fn)
                (*fn)();
        }
    }

    if (fini_fn)
        fini_fn();

    exit(rc);
}

void *memcpy(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
    return dest;
}

void *memmove(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s) {
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    } else if (d > s) {
        for (size_t i = n; i > 0; i--)
            d[i - 1] = s[i - 1];
    }
    return dest;
}

void *memset(void *s, int c, size_t n)
{
    unsigned char *p = (unsigned char *)s;
    for (size_t i = 0; i < n; i++)
        p[i] = (unsigned char)c;
    return s;
}

int bcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }

int memcmp(const void *s1, const void *s2, size_t n)
{
    const unsigned char *a = (const unsigned char *)s1;
    const unsigned char *b = (const unsigned char *)s2;
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i])
            return (int)a[i] - (int)b[i];
    }
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const unsigned char *p = (const unsigned char *)s;
    for (size_t i = 0; i < n; i++) {
        if (p[i] == (unsigned char)c)
            return (void *)(p + i);
    }
    return NULL;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s && s[n])
        n++;
    return n;
}

size_t strnlen(const char *s, size_t maxlen)
{
    size_t n = 0;
    while (s && n < maxlen && s[n])
        n++;
    return n;
}

char *strcpy(char *dest, const char *src)
{
    size_t i = 0;
    while ((dest[i] = src[i]) != '\0')
        i++;
    return dest;
}

char *strncpy(char *dest, const char *src, size_t n)
{
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++)
        dest[i] = src[i];
    for (; i < n; i++)
        dest[i] = '\0';
    return dest;
}

char *strcat(char *dest, const char *src)
{
    strcpy(dest + strlen(dest), src);
    return dest;
}

char *strncat(char *dest, const char *src, size_t n)
{
    size_t d = strlen(dest);
    size_t i = 0;
    for (; i < n && src[i] != '\0'; i++)
        dest[d + i] = src[i];
    dest[d + i] = '\0';
    return dest;
}

int strcmp(const char *s1, const char *s2)
{
    while (*s1 && *s1 == *s2) {
        s1++;
        s2++;
    }
    return (unsigned char)*s1 - (unsigned char)*s2;
}

int strncmp(const char *s1, const char *s2, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s1[i] != s2[i] || s1[i] == '\0')
            return (unsigned char)s1[i] - (unsigned char)s2[i];
    }
    return 0;
}

int strcoll(const char *s1, const char *s2) { return strcmp(s1, s2); }
int strcoll_l(const char *s1, const char *s2, locale_t loc) { (void)loc; return strcmp(s1, s2); }

size_t strxfrm(char *dest, const char *src, size_t n)
{
    size_t len = strlen(src);
    if (dest && n > 0) {
        size_t copy = len < n - 1 ? len : n - 1;
        memcpy(dest, src, copy);
        dest[copy] = '\0';
    }
    return len;
}

size_t strxfrm_l(char *dest, const char *src, size_t n, locale_t loc)
{
    (void)loc;
    return strxfrm(dest, src, n);
}

char *strchr(const char *s, int c)
{
    for (; *s; s++) {
        if (*s == (char)c)
            return (char *)s;
    }
    return (char)c == '\0' ? (char *)s : NULL;
}

char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    for (; *s; s++) {
        if (*s == (char)c)
            last = s;
    }
    return (char)c == '\0' ? (char *)s : (char *)last;
}

char *strstr(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0)
        return (char *)haystack;
    for (; *haystack; haystack++) {
        if (*haystack == *needle && strncmp(haystack, needle, nlen) == 0)
            return (char *)haystack;
    }
    return NULL;
}

size_t strspn(const char *s, const char *accept)
{
    size_t n = 0;
    while (s[n] && strchr(accept, s[n]))
        n++;
    return n;
}

size_t strcspn(const char *s, const char *reject)
{
    size_t n = 0;
    while (s[n] && !strchr(reject, s[n]))
        n++;
    return n;
}

char *strpbrk(const char *s, const char *accept)
{
    for (; *s; s++) {
        if (strchr(accept, *s))
            return (char *)s;
    }
    return NULL;
}

char *strtok_r(char *str, const char *delim, char **saveptr)
{
    if (!str)
        str = *saveptr;
    if (!str)
        return NULL;
    str += strspn(str, delim);
    if (*str == '\0') {
        *saveptr = NULL;
        return NULL;
    }
    char *end = str + strcspn(str, delim);
    if (*end) {
        *end = '\0';
        *saveptr = end + 1;
    } else {
        *saveptr = NULL;
    }
    return str;
}

char *strtok(char *str, const char *delim)
{
    static char *saved = NULL;
    return strtok_r(str, delim, &saved);
}

static unsigned char g_stub_heap[1024 * 1024];
static size_t g_stub_heap_off = 0;

void *malloc(size_t size)
{
    if (size == 0)
        size = 16;
    size = (size + 15) & ~((size_t)15);
    if (g_stub_heap_off + size > sizeof(g_stub_heap)) {
        g_stub_errno = ENOMEM;
        return NULL;
    }
    void *p = &g_stub_heap[g_stub_heap_off];
    g_stub_heap_off += size;
    return p;
}

void *calloc(size_t nmemb, size_t size)
{
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p)
        memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size)
{
    void *n = malloc(size);
    if (n && ptr)
        memcpy(n, ptr, size);
    return n;
}

void free(void *ptr) { (void)ptr; }

void *aligned_alloc(size_t alignment, size_t size)
{
    if (alignment < 16)
        alignment = 16;
    size_t pad = alignment - 1;
    uintptr_t raw = (uintptr_t)malloc(size + pad);
    if (!raw)
        return NULL;
    return (void *)((raw + pad) & ~(uintptr_t)pad);
}

int posix_memalign(void **memptr, size_t alignment, size_t size)
{
    void *p = aligned_alloc(alignment, size);
    if (!p)
        return ENOMEM;
    *memptr = p;
    return 0;
}

char *strdup(const char *s)
{
    size_t len = strlen(s) + 1;
    char *p = (char *)malloc(len);
    if (p)
        memcpy(p, s, len);
    return p;
}

char *strndup(const char *s, size_t n)
{
    size_t len = strnlen(s, n);
    char *p = (char *)malloc(len + 1);
    if (p) {
        memcpy(p, s, len);
        p[len] = '\0';
    }
    return p;
}

char *strerror(int errnum) { (void)errnum; return (char *)"error"; }

int strerror_r(int errnum, char *buf, size_t buflen)
{
    (void)errnum;
    if (buf && buflen > 0)
        strncpy(buf, "error", buflen - 1);
    return 0;
}

int strcasecmp(const char *s1, const char *s2)
{
    while (*s1 && tolower((unsigned char)*s1) == tolower((unsigned char)*s2)) {
        s1++;
        s2++;
    }
    return tolower((unsigned char)*s1) - tolower((unsigned char)*s2);
}

int strncasecmp(const char *s1, const char *s2, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int a = tolower((unsigned char)s1[i]);
        int b = tolower((unsigned char)s2[i]);
        if (a != b || s1[i] == '\0')
            return a - b;
    }
    return 0;
}

int ffs(int i) { return __builtin_ffs(i); }

int isalnum(int c)  { return isalpha(c) || isdigit(c); }
int isalpha(int c)  { return isupper(c) || islower(c); }
int isascii(int c)  { return (unsigned)c <= 127u; }
int isblank(int c)  { return c == ' ' || c == '\t'; }
int iscntrl(int c)  { return (c >= 0 && c < 0x20) || c == 0x7f; }
int isdigit(int c)  { return c >= '0' && c <= '9'; }
int isgraph(int c)  { return c > 0x20 && c < 0x7f; }
int islower(int c)  { return c >= 'a' && c <= 'z'; }
int isprint(int c)  { return c >= 0x20 && c < 0x7f; }
int ispunct(int c)  { return isgraph(c) && !isalnum(c); }
int isspace(int c)  { return c == ' ' || (c >= '\t' && c <= '\r'); }
int isupper(int c)  { return c >= 'A' && c <= 'Z'; }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int tolower(int c)  { return isupper(c) ? (c - 'A' + 'a') : c; }
int toupper(int c)  { return islower(c) ? (c - 'a' + 'A') : c; }

int isalnum_l(int c, locale_t loc)  { (void)loc; return isalnum(c); }
int isalpha_l(int c, locale_t loc)  { (void)loc; return isalpha(c); }
int isblank_l(int c, locale_t loc)  { (void)loc; return isblank(c); }
int iscntrl_l(int c, locale_t loc)  { (void)loc; return iscntrl(c); }
int isdigit_l(int c, locale_t loc)  { (void)loc; return isdigit(c); }
int isgraph_l(int c, locale_t loc)  { (void)loc; return isgraph(c); }
int islower_l(int c, locale_t loc)  { (void)loc; return islower(c); }
int isprint_l(int c, locale_t loc)  { (void)loc; return isprint(c); }
int ispunct_l(int c, locale_t loc)  { (void)loc; return ispunct(c); }
int isspace_l(int c, locale_t loc)  { (void)loc; return isspace(c); }
int isupper_l(int c, locale_t loc)  { (void)loc; return isupper(c); }
int isxdigit_l(int c, locale_t loc) { (void)loc; return isxdigit(c); }
int tolower_l(int c, locale_t loc)  { (void)loc; return tolower(c); }
int toupper_l(int c, locale_t loc)  { (void)loc; return toupper(c); }

static struct lconv g_lconv = {
    ".", "", "", "", "", "", "", "", "", "",
    127, 127, 127, 127, 127, 127, 127, 127,
    127, 127, 127, 127, 127, 127
};

char *setlocale(int category, const char *locale) { (void)category; (void)locale; return (char *)"C"; }
struct lconv *localeconv(void) { return &g_lconv; }
locale_t newlocale(int mask, const char *loc, locale_t base) { (void)mask; (void)loc; (void)base; return (locale_t)1; }
void freelocale(locale_t loc) { (void)loc; }
locale_t uselocale(locale_t loc) { (void)loc; return (locale_t)1; }
locale_t duplocale(locale_t loc) { (void)loc; return (locale_t)1; }
char *nl_langinfo(nl_item item) { (void)item; return (char *)"UTF-8"; }
char *nl_langinfo_l(nl_item item, locale_t loc) { (void)item; (void)loc; return (char *)"UTF-8"; }
nl_catd catopen(const char *name, int flag) { (void)name; (void)flag; return (nl_catd)-1; }
char *catgets(nl_catd cat, int set, int msg, const char *s) { (void)cat; (void)set; (void)msg; return (char *)s; }
int catclose(nl_catd cat) { (void)cat; return 0; }

int abs(int j) { return j < 0 ? -j : j; }
long labs(long j) { return j < 0 ? -j : j; }
long long llabs(long long j) { return j < 0 ? -j : j; }
div_t div(int n, int d) { div_t r = { n / d, n % d }; return r; }
ldiv_t ldiv(long n, long d) { ldiv_t r = { n / d, n % d }; return r; }
lldiv_t lldiv(long long n, long long d) { lldiv_t r = { n / d, n % d }; return r; }
intmax_t imaxabs(intmax_t j) { return j < 0 ? -j : j; }
imaxdiv_t imaxdiv(intmax_t n, intmax_t d) { imaxdiv_t r = { n / d, n % d }; return r; }

long strtol(const char *nptr, char **endptr, int base)
{
    (void)base;
    long v = 0;
    while (*nptr >= '0' && *nptr <= '9')
        v = v * 10 + (*nptr++ - '0');
    if (endptr)
        *endptr = (char *)nptr;
    return v;
}
unsigned long strtoul(const char *nptr, char **endptr, int base) { return (unsigned long)strtol(nptr, endptr, base); }
long long strtoll(const char *nptr, char **endptr, int base) { return (long long)strtol(nptr, endptr, base); }
unsigned long long strtoull(const char *nptr, char **endptr, int base) { return (unsigned long long)strtol(nptr, endptr, base); }
intmax_t strtoimax(const char *nptr, char **endptr, int base) { return strtoll(nptr, endptr, base); }
uintmax_t strtoumax(const char *nptr, char **endptr, int base) { return strtoull(nptr, endptr, base); }
float strtof(const char *nptr, char **endptr) { if (endptr) *endptr = (char *)nptr; return 0.0f; }
double strtod(const char *nptr, char **endptr) { if (endptr) *endptr = (char *)nptr; return 0.0; }
long double strtold(const char *nptr, char **endptr) { if (endptr) *endptr = (char *)nptr; return 0.0L; }
float strtof_l(const char *nptr, char **endptr, locale_t loc) { (void)loc; return strtof(nptr, endptr); }
double strtod_l(const char *nptr, char **endptr, locale_t loc) { (void)loc; return strtod(nptr, endptr); }
long double strtold_l(const char *nptr, char **endptr, locale_t loc) { (void)loc; return strtold(nptr, endptr); }
long long strtoll_l(const char *nptr, char **endptr, int base, locale_t loc) { (void)loc; return strtoll(nptr, endptr, base); }
unsigned long long strtoull_l(const char *nptr, char **endptr, int base, locale_t loc) { (void)loc; return strtoull(nptr, endptr, base); }
int atoi(const char *nptr) { return (int)strtol(nptr, NULL, 10); }
long atol(const char *nptr) { return strtol(nptr, NULL, 10); }
long long atoll(const char *nptr) { return strtoll(nptr, NULL, 10); }
double atof(const char *nptr) { return strtod(nptr, NULL); }

static unsigned int g_rand_seed = 1;
int rand(void) { g_rand_seed = g_rand_seed * 1103515245U + 12345U; return (int)((g_rand_seed >> 16) & 0x7fff); }
void srand(unsigned int seed) { g_rand_seed = seed; }
uint32_t arc4random(void) { return (uint32_t)rand(); }
void arc4random_buf(void *buf, size_t nbytes) { memset(buf, 0, nbytes); }
char *getenv(const char *name) { (void)name; return NULL; }
int setenv(const char *name, const char *val, int ow) { (void)name; (void)val; (void)ow; return 0; }
int unsetenv(const char *name) { (void)name; return 0; }
int putenv(char *s) { (void)s; return 0; }
int system(const char *cmd) { (void)cmd; return -1; }
char *realpath(const char *p, char *r) { (void)p; (void)r; return NULL; }
int mkstemp(char *t) { (void)t; return -1; }
char *mkdtemp(char *t) { (void)t; return NULL; }
void qsort(void *b, size_t n, size_t s, int (*cmp)(const void *, const void *)) { (void)b; (void)n; (void)s; (void)cmp; }
void *bsearch(const void *k, const void *b, size_t n, size_t s, int (*cmp)(const void *, const void *)) { (void)k; (void)b; (void)n; (void)s; (void)cmp; return NULL; }
int mblen(const char *s, size_t n) { (void)n; return s && *s ? 1 : 0; }
int mbtowc(wchar_t *pwc, const char *s, size_t n) { (void)n; if (!s) return 0; if (pwc) *pwc = (unsigned char)*s; return *s ? 1 : 0; }
int wctomb(char *s, wchar_t wc) { if (!s) return 0; *s = (char)wc; return 1; }
size_t mbstowcs(wchar_t *d, const char *s, size_t n) { size_t i = 0; while (i < n && s[i]) { d[i] = (unsigned char)s[i]; i++; } if (i < n) d[i] = 0; return i; }
size_t wcstombs(char *d, const wchar_t *s, size_t n) { size_t i = 0; while (i < n && s[i]) { d[i] = (char)s[i]; i++; } if (i < n) d[i] = 0; return i; }

FILE *fopen(const char *p, const char *m) { (void)p; (void)m; return NULL; }
FILE *fdopen(int fd, const char *m) { (void)fd; (void)m; return NULL; }
FILE *freopen(const char *p, const char *m, FILE *f) { (void)p; (void)m; (void)f; return NULL; }
int fclose(FILE *f) { (void)f; return 0; }
size_t fread(void *p, size_t s, size_t n, FILE *f) { (void)p; (void)s; (void)n; (void)f; return 0; }
size_t fwrite(const void *p, size_t s, size_t n, FILE *f) { (void)p; (void)f; return s ? n : 0; }
int fseek(FILE *f, long o, int w) { (void)f; (void)o; (void)w; return -1; }
long ftell(FILE *f) { (void)f; return -1; }
int fseeko(FILE *f, off_t o, int w) { (void)f; (void)o; (void)w; return -1; }
off_t ftello(FILE *f) { (void)f; return -1; }
void rewind(FILE *f) { (void)f; }
int fgetpos(FILE *f, fpos_t *p) { (void)f; (void)p; return -1; }
int fsetpos(FILE *f, const fpos_t *p) { (void)f; (void)p; return -1; }
int fflush(FILE *f) { (void)f; return 0; }
int fgetc(FILE *f) { (void)f; return EOF; }
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return EOF; }
char *fgets(char *s, int n, FILE *f) { (void)s; (void)n; (void)f; return NULL; }
int fputc(int c, FILE *f) { (void)f; return c; }
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return c; }
int fputs(const char *s, FILE *f) { (void)s; (void)f; return 0; }
int puts(const char *s) { (void)s; return 0; }
int ungetc(int c, FILE *f) { (void)f; return c; }
int feof(FILE *f) { return f ? f->eof : 0; }
int ferror(FILE *f) { return f ? f->err : 0; }
void clearerr(FILE *f) { if (f) { f->eof = 0; f->err = 0; } }
void setbuf(FILE *f, char *b) { (void)f; (void)b; }
int setvbuf(FILE *f, char *b, int m, size_t s) { (void)f; (void)b; (void)m; (void)s; return 0; }
int fileno(FILE *f) { return f ? f->fd : -1; }
void flockfile(FILE *f) { (void)f; }
int ftrylockfile(FILE *f) { (void)f; return 0; }
void funlockfile(FILE *f) { (void)f; }
int getc_unlocked(FILE *f) { return fgetc(f); }
int putc_unlocked(int c, FILE *f) { return fputc(c, f); }
int printf(const char *fmt, ...) { (void)fmt; return 0; }
int fprintf(FILE *f, const char *fmt, ...) { (void)f; (void)fmt; return 0; }
int dprintf(int fd, const char *fmt, ...) { (void)fd; (void)fmt; return 0; }
int sprintf(char *s, const char *fmt, ...) { (void)fmt; if (s) *s = '\0'; return 0; }
int snprintf(char *s, size_t n, const char *fmt, ...) { (void)fmt; if (s && n) *s = '\0'; return 0; }
int asprintf(char **sp, const char *fmt, ...) { (void)fmt; if (sp) *sp = strdup(""); return 0; }
int vprintf(const char *fmt, va_list ap) { (void)fmt; (void)ap; return 0; }
int vfprintf(FILE *f, const char *fmt, va_list ap) { (void)f; (void)fmt; (void)ap; return 0; }
int vdprintf(int fd, const char *fmt, va_list ap) { (void)fd; (void)fmt; (void)ap; return 0; }
int vsprintf(char *s, const char *fmt, va_list ap) { (void)fmt; (void)ap; if (s) *s = '\0'; return 0; }
int vsnprintf(char *s, size_t n, const char *fmt, va_list ap) { (void)fmt; (void)ap; if (s && n) *s = '\0'; return 0; }
int vasprintf(char **sp, const char *fmt, va_list ap) { (void)fmt; (void)ap; if (sp) *sp = strdup(""); return 0; }
int scanf(const char *fmt, ...) { (void)fmt; return EOF; }
int fscanf(FILE *f, const char *fmt, ...) { (void)f; (void)fmt; return EOF; }
int sscanf(const char *s, const char *fmt, ...) { (void)s; (void)fmt; return EOF; }
int vscanf(const char *fmt, va_list ap) { (void)fmt; (void)ap; return EOF; }
int vfscanf(FILE *f, const char *fmt, va_list ap) { (void)f; (void)fmt; (void)ap; return EOF; }
int vsscanf(const char *s, const char *fmt, va_list ap) { (void)s; (void)fmt; (void)ap; return EOF; }
int remove(const char *p) { (void)p; return -1; }
int rename(const char *o, const char *n) { (void)o; (void)n; return -1; }
FILE *tmpfile(void) { return NULL; }
char *tmpnam(char *s) { (void)s; return NULL; }
void perror(const char *s) { (void)s; }
FILE *popen(const char *c, const char *t) { (void)c; (void)t; return NULL; }
int pclose(FILE *f) { (void)f; return -1; }
ssize_t getdelim(char **l, size_t *n, int d, FILE *f) { (void)l; (void)n; (void)d; (void)f; return -1; }
ssize_t getline(char **l, size_t *n, FILE *f) { (void)l; (void)n; (void)f; return -1; }

wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) { return (wchar_t *)memcpy(d, s, n * sizeof(wchar_t)); }
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) { return (wchar_t *)memmove(d, s, n * sizeof(wchar_t)); }
wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n) { for (size_t i = 0; i < n; i++) s[i] = c; return s; }
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) { for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1; return 0; }
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) { for (size_t i = 0; i < n; i++) if (s[i] == c) return (wchar_t *)(s + i); return NULL; }
size_t wcslen(const wchar_t *s) { size_t n = 0; while (s && s[n]) n++; return n; }
size_t wcsnlen(const wchar_t *s, size_t m) { size_t n = 0; while (s && n < m && s[n]) n++; return n; }
wchar_t *wcscpy(wchar_t *d, const wchar_t *s) { size_t i = 0; while ((d[i] = s[i]) != 0) i++; return d; }
wchar_t *wcsncpy(wchar_t *d, const wchar_t *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
wchar_t *wcscat(wchar_t *d, const wchar_t *s) { wcscpy(d + wcslen(d), s); return d; }
wchar_t *wcsncat(wchar_t *d, const wchar_t *s, size_t n) { size_t dl = wcslen(d), i = 0; for (; i < n && s[i]; i++) d[dl + i] = s[i]; d[dl + i] = 0; return d; }
int wcscmp(const wchar_t *a, const wchar_t *b) { while (*a && *a == *b) { a++; b++; } return *a < *b ? -1 : (*a > *b ? 1 : 0); }
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n) { for (size_t i = 0; i < n; i++) { if (a[i] != b[i] || !a[i]) return a[i] < b[i] ? -1 : (a[i] > b[i] ? 1 : 0); } return 0; }
int wcscoll(const wchar_t *a, const wchar_t *b) { return wcscmp(a, b); }
int wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l) { (void)l; return wcscmp(a, b); }
size_t wcsxfrm(wchar_t *d, const wchar_t *s, size_t n) { size_t l = wcslen(s); if (d && n) { size_t c = l < n - 1 ? l : n - 1; wmemcpy(d, s, c); d[c] = 0; } return l; }
size_t wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, locale_t l) { (void)l; return wcsxfrm(d, s, n); }
wchar_t *wcschr(const wchar_t *s, wchar_t c) { for (; *s; s++) if (*s == c) return (wchar_t *)s; return c == 0 ? (wchar_t *)s : NULL; }
wchar_t *wcsrchr(const wchar_t *s, wchar_t c) { const wchar_t *r = NULL; for (; *s; s++) if (*s == c) r = s; return c == 0 ? (wchar_t *)s : (wchar_t *)r; }
wchar_t *wcsstr(const wchar_t *h, const wchar_t *n) { size_t nl = wcslen(n); if (!nl) return (wchar_t *)h; for (; *h; h++) if (!wcsncmp(h, n, nl)) return (wchar_t *)h; return NULL; }
wchar_t *wcspbrk(const wchar_t *s, const wchar_t *a) { for (; *s; s++) if (wcschr(a, *s)) return (wchar_t *)s; return NULL; }
size_t wcsspn(const wchar_t *s, const wchar_t *a) { size_t n = 0; while (s[n] && wcschr(a, s[n])) n++; return n; }
size_t wcscspn(const wchar_t *s, const wchar_t *r) { size_t n = 0; while (s[n] && !wcschr(r, s[n])) n++; return n; }
wchar_t *wcstok(wchar_t *s, const wchar_t *d, wchar_t **p) { (void)s; (void)d; (void)p; return NULL; }
float wcstof(const wchar_t *n, wchar_t **e) { if (e) *e = (wchar_t *)n; return 0.0f; }
double wcstod(const wchar_t *n, wchar_t **e) { if (e) *e = (wchar_t *)n; return 0.0; }
long double wcstold(const wchar_t *n, wchar_t **e) { if (e) *e = (wchar_t *)n; return 0.0L; }
long wcstol(const wchar_t *n, wchar_t **e, int b) { (void)b; if (e) *e = (wchar_t *)n; return 0; }
unsigned long wcstoul(const wchar_t *n, wchar_t **e, int b) { (void)b; if (e) *e = (wchar_t *)n; return 0; }
long long wcstoll(const wchar_t *n, wchar_t **e, int b) { (void)b; if (e) *e = (wchar_t *)n; return 0; }
unsigned long long wcstoull(const wchar_t *n, wchar_t **e, int b) { (void)b; if (e) *e = (wchar_t *)n; return 0; }
wint_t btowc(int c) { return (c >= 0 && c < 128) ? (wint_t)c : WEOF; }
int wctob(wint_t c) { return (c < 128) ? (int)c : EOF; }
int mbsinit(const mbstate_t *ps) { return !ps || ps->__count == 0; }
size_t mbrlen(const char *s, size_t n, mbstate_t *ps) { return mbrtowc(NULL, s, n, ps); }
size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps) { (void)ps; if (!s || !n) return 0; if (pwc) *pwc = (unsigned char)*s; return *s ? 1 : 0; }
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps) { (void)ps; if (!s) return 1; *s = (char)wc; return 1; }
size_t mbsrtowcs(wchar_t *d, const char **s, size_t l, mbstate_t *ps) { (void)ps; size_t i = 0; const char *p = *s; while (i < l && p[i]) { if (d) d[i] = (unsigned char)p[i]; i++; } *s = p[i] ? (p + i) : NULL; return i; }
size_t wcsrtombs(char *d, const wchar_t **s, size_t l, mbstate_t *ps) { (void)ps; size_t i = 0; const wchar_t *p = *s; while (i < l && p[i]) { if (d) d[i] = (char)p[i]; i++; } *s = p[i] ? (p + i) : NULL; return i; }
size_t mbsnrtowcs(wchar_t *d, const char **s, size_t nms, size_t l, mbstate_t *ps) { (void)nms; return mbsrtowcs(d, s, l, ps); }
size_t wcsnrtombs(char *d, const wchar_t **s, size_t nwc, size_t l, mbstate_t *ps) { (void)nwc; return wcsrtombs(d, s, l, ps); }
int swprintf(wchar_t *s, size_t n, const wchar_t *f, ...) { (void)f; if (s && n) *s = 0; return 0; }
int vswprintf(wchar_t *s, size_t n, const wchar_t *f, va_list a) { (void)f; (void)a; if (s && n) *s = 0; return 0; }
int swscanf(const wchar_t *s, const wchar_t *f, ...) { (void)s; (void)f; return EOF; }
int vswscanf(const wchar_t *s, const wchar_t *f, va_list a) { (void)s; (void)f; (void)a; return EOF; }
int wprintf(const wchar_t *f, ...) { (void)f; return 0; }
int fwprintf(FILE *st, const wchar_t *f, ...) { (void)st; (void)f; return 0; }
int vwprintf(const wchar_t *f, va_list a) { (void)f; (void)a; return 0; }
int vfwprintf(FILE *st, const wchar_t *f, va_list a) { (void)st; (void)f; (void)a; return 0; }
int wscanf(const wchar_t *f, ...) { (void)f; return EOF; }
int fwscanf(FILE *st, const wchar_t *f, ...) { (void)st; (void)f; return EOF; }
int vwscanf(const wchar_t *f, va_list a) { (void)f; (void)a; return EOF; }
int vfwscanf(FILE *st, const wchar_t *f, va_list a) { (void)st; (void)f; (void)a; return EOF; }
wint_t fgetwc(FILE *st) { (void)st; return WEOF; }
wint_t getwc(FILE *st) { return fgetwc(st); }
wint_t getwchar(void) { return WEOF; }
wint_t fputwc(wchar_t wc, FILE *st) { (void)st; return (wint_t)wc; }
wint_t putwc(wchar_t wc, FILE *st) { return fputwc(wc, st); }
wint_t putwchar(wchar_t wc) { return (wint_t)wc; }
wchar_t *fgetws(wchar_t *ws, int n, FILE *st) { (void)ws; (void)n; (void)st; return NULL; }
int fputws(const wchar_t *ws, FILE *st) { (void)ws; (void)st; return 0; }
wint_t ungetwc(wint_t wc, FILE *st) { (void)st; return wc; }
int fwide(FILE *st, int m) { (void)st; return m; }
size_t wcsftime(wchar_t *w, size_t m, const wchar_t *f, const struct tm *t) { (void)w; (void)m; (void)f; (void)t; return 0; }

size_t mbrtoc16(char16_t *p, const char *s, size_t n, mbstate_t *ps) { (void)ps; if (!s || !n) return 0; if (p) *p = (unsigned char)*s; return *s ? 1 : 0; }
size_t c16rtomb(char *s, char16_t c, mbstate_t *ps) { (void)ps; if (s) *s = (char)c; return 1; }
size_t mbrtoc32(char32_t *p, const char *s, size_t n, mbstate_t *ps) { (void)ps; if (!s || !n) return 0; if (p) *p = (unsigned char)*s; return *s ? 1 : 0; }
size_t c32rtomb(char *s, char32_t c, mbstate_t *ps) { (void)ps; if (s) *s = (char)c; return 1; }

int iswalnum(wint_t wc)  { return wc < 128 && isalnum((int)wc); }
int iswalpha(wint_t wc)  { return wc < 128 && isalpha((int)wc); }
int iswblank(wint_t wc)  { return wc < 128 && isblank((int)wc); }
int iswcntrl(wint_t wc)  { return wc < 128 && iscntrl((int)wc); }
int iswdigit(wint_t wc)  { return wc < 128 && isdigit((int)wc); }
int iswgraph(wint_t wc)  { return wc < 128 && isgraph((int)wc); }
int iswlower(wint_t wc)  { return wc < 128 && islower((int)wc); }
int iswprint(wint_t wc)  { return wc < 128 && isprint((int)wc); }
int iswpunct(wint_t wc)  { return wc < 128 && ispunct((int)wc); }
int iswspace(wint_t wc)  { return wc < 128 && isspace((int)wc); }
int iswupper(wint_t wc)  { return wc < 128 && isupper((int)wc); }
int iswxdigit(wint_t wc) { return wc < 128 && isxdigit((int)wc); }
wint_t towlower(wint_t wc) { return wc < 128 ? (wint_t)tolower((int)wc) : wc; }
wint_t towupper(wint_t wc) { return wc < 128 ? (wint_t)toupper((int)wc) : wc; }
wctype_t wctype(const char *p) { (void)p; return 0; }
int iswctype(wint_t wc, wctype_t d) { (void)wc; (void)d; return 0; }
wctrans_t wctrans(const char *c) { (void)c; return NULL; }
wint_t towctrans(wint_t wc, wctrans_t d) { (void)d; return wc; }
int iswalnum_l(wint_t wc, locale_t l)  { (void)l; return iswalnum(wc); }
int iswalpha_l(wint_t wc, locale_t l)  { (void)l; return iswalpha(wc); }
int iswblank_l(wint_t wc, locale_t l)  { (void)l; return iswblank(wc); }
int iswcntrl_l(wint_t wc, locale_t l)  { (void)l; return iswcntrl(wc); }
int iswdigit_l(wint_t wc, locale_t l)  { (void)l; return iswdigit(wc); }
int iswgraph_l(wint_t wc, locale_t l)  { (void)l; return iswgraph(wc); }
int iswlower_l(wint_t wc, locale_t l)  { (void)l; return iswlower(wc); }
int iswprint_l(wint_t wc, locale_t l)  { (void)l; return iswprint(wc); }
int iswpunct_l(wint_t wc, locale_t l)  { (void)l; return iswpunct(wc); }
int iswspace_l(wint_t wc, locale_t l)  { (void)l; return iswspace(wc); }
int iswupper_l(wint_t wc, locale_t l)  { (void)l; return iswupper(wc); }
int iswxdigit_l(wint_t wc, locale_t l) { (void)l; return iswxdigit(wc); }
wint_t towlower_l(wint_t wc, locale_t l) { (void)l; return towlower(wc); }
wint_t towupper_l(wint_t wc, locale_t l) { (void)l; return towupper(wc); }
int iswctype_l(wint_t wc, wctype_t d, locale_t l) { (void)l; return iswctype(wc, d); }
wctype_t wctype_l(const char *p, locale_t l) { (void)l; return wctype(p); }

time_t time(time_t *t) { if (t) *t = 0; return 0; }
clock_t clock(void) { return 0; }
double difftime(time_t t1, time_t t0) { return (double)(t1 - t0); }
time_t mktime(struct tm *tm) { (void)tm; return 0; }
struct tm *gmtime(const time_t *tp) { static struct tm t; (void)tp; return &t; }
struct tm *localtime(const time_t *tp) { return gmtime(tp); }
struct tm *gmtime_r(const time_t *tp, struct tm *r) { (void)tp; memset(r, 0, sizeof(*r)); return r; }
struct tm *localtime_r(const time_t *tp, struct tm *r) { return gmtime_r(tp, r); }
char *asctime(const struct tm *tm) { (void)tm; return (char *)"Thu Jan  1 00:00:00 1970\n"; }
char *ctime(const time_t *tp) { (void)tp; return (char *)"Thu Jan  1 00:00:00 1970\n"; }
size_t strftime(char *s, size_t m, const char *f, const struct tm *t) { (void)f; (void)t; if (s && m) *s = '\0'; return 0; }
size_t strftime_l(char *s, size_t m, const char *f, const struct tm *t, locale_t l) { (void)l; return strftime(s, m, f, t); }
int nanosleep(const struct timespec *req, struct timespec *rem) { (void)req; (void)rem; return 0; }
int clock_gettime(clockid_t id, struct timespec *tp)
{
    long result;
    __asm__ volatile ("syscall" : "=a"(result) : "a"(228L), "D"((long)id), "S"(tp)
                      : "rcx", "r11", "memory");
    if (result < 0) {
        errno = (int)-result;
        return -1;
    }
    return 0;
}
int clock_getres(clockid_t id, struct timespec *res) { (void)id; if (res) { res->tv_sec = 0; res->tv_nsec = 1000; } return 0; }
int timespec_get(struct timespec *ts, int base) { (void)base; return clock_gettime(CLOCK_REALTIME, ts) == 0 ? base : 0; }
int gettimeofday(struct timeval *tv, struct timezone *tz) { (void)tz; if (tv) { tv->tv_sec = 0; tv->tv_usec = 0; } return 0; }
int statvfs(const char *path, struct statvfs *buf)
{
    (void)path;
    (void)buf;
    errno = ENOSYS;
    return -1;
}

int utimes(const char *path, const struct timeval times[2])
{
    (void)path;
    (void)times;
    errno = ENOSYS;
    return -1;
}

int sched_yield(void) { return 0; }
int sched_get_priority_max(int p) { (void)p; return 0; }
int sched_get_priority_min(int p) { (void)p; return 0; }

int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) { (void)t; (void)a; (void)fn; (void)arg; return EPERM; }
int pthread_join(pthread_t t, void **r) { (void)t; (void)r; return 0; }
int pthread_detach(pthread_t t) { (void)t; return 0; }
pthread_t pthread_self(void) { return 1; }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
_Noreturn void pthread_exit(void *r) { (void)r; _exit(0); }
int pthread_once(pthread_once_t *o, void (*fn)(void)) { if (*o == 0) { *o = 1; fn(); } return 0; }
int pthread_attr_init(pthread_attr_t *a) { memset(a, 0, sizeof(*a)); return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int d) { (void)a; (void)d; return 0; }
static void *g_pthread_keys[PTHREAD_KEYS_MAX];
static int g_pthread_key_next = 0;
int pthread_key_create(pthread_key_t *k, void (*d)(void *)) { (void)d; if (g_pthread_key_next >= PTHREAD_KEYS_MAX) return EAGAIN; *k = (pthread_key_t)g_pthread_key_next++; return 0; }
int pthread_key_delete(pthread_key_t k) { (void)k; return 0; }
void *pthread_getspecific(pthread_key_t k) { return (k < PTHREAD_KEYS_MAX) ? g_pthread_keys[k] : NULL; }
int pthread_setspecific(pthread_key_t k, const void *v) { if (k < PTHREAD_KEYS_MAX) { g_pthread_keys[k] = (void *)v; return 0; } return EINVAL; }
int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { (void)a; memset(m, 0, sizeof(*m)); return 0; }
int pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_lock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_trylock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_unlock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutexattr_init(pthread_mutexattr_t *a) { memset(a, 0, sizeof(*a)); return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int t) { (void)a; (void)t; return 0; }
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { (void)a; memset(c, 0, sizeof(*c)); return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { (void)c; (void)m; return 0; }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t) { (void)c; (void)m; (void)t; return ETIMEDOUT; }
int pthread_cond_signal(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { (void)c; return 0; }
int pthread_condattr_init(pthread_condattr_t *a) { memset(a, 0, sizeof(*a)); return 0; }
int pthread_condattr_destroy(pthread_condattr_t *a) { (void)a; return 0; }
int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t c) { (void)a; (void)c; return 0; }
int pthread_rwlock_init(pthread_rwlock_t *r, const pthread_rwlockattr_t *a) { (void)a; memset(r, 0, sizeof(*r)); return 0; }
int pthread_rwlock_destroy(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_rdlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_wrlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_unlock(pthread_rwlock_t *r) { (void)r; return 0; }

ssize_t read(int fd, void *buf, size_t c) { (void)fd; (void)buf; (void)c; return -1; }
ssize_t write(int fd, const void *buf, size_t c) { (void)fd; (void)buf; return (ssize_t)c; }
ssize_t pread(int fd, void *buf, size_t c, off_t o) { (void)fd; (void)buf; (void)c; (void)o; return -1; }
ssize_t pwrite(int fd, const void *buf, size_t c, off_t o) { (void)fd; (void)buf; (void)c; (void)o; return -1; }
int close(int fd) { (void)fd; return 0; }
off_t lseek(int fd, off_t o, int w) { (void)fd; (void)o; (void)w; return -1; }
int dup(int fd) { (void)fd; return -1; }
int dup2(int o, int n) { (void)o; (void)n; return -1; }
int pipe(int p[2]) { (void)p; return -1; }
int isatty(int fd) { (void)fd; return 0; }
int access(const char *p, int m) { (void)p; (void)m; return -1; }
int unlink(const char *p) { (void)p; return -1; }
int rmdir(const char *p) { (void)p; return -1; }
int link(const char *o, const char *n) { (void)o; (void)n; return -1; }
int symlink(const char *t, const char *l) { (void)t; (void)l; return -1; }
ssize_t readlink(const char *p, char *b, size_t s) { (void)p; (void)b; (void)s; return -1; }
int chdir(const char *p) { (void)p; return -1; }
char *getcwd(char *b, size_t s) { (void)b; (void)s; return NULL; }
int fsync(int fd) { (void)fd; return 0; }
int fdatasync(int fd) { (void)fd; return 0; }
int truncate(const char *p, off_t l) { (void)p; (void)l; return -1; }
int ftruncate(int fd, off_t l) { (void)fd; (void)l; return -1; }
int chown(const char *p, uid_t u, gid_t g) { (void)p; (void)u; (void)g; return -1; }
unsigned int sleep(unsigned int s) { (void)s; return 0; }
int usleep(useconds_t u) { (void)u; return 0; }
pid_t fork(void) { return -1; }
int execve(const char *p, char *const a[], char *const e[]) { (void)p; (void)a; (void)e; return -1; }
int execv(const char *p, char *const a[]) { return execve(p, a, environ); }
int execvp(const char *f, char *const a[]) { return execve(f, a, environ); }
pid_t getpid(void) { return 1; }
pid_t getppid(void) { return 1; }
uid_t getuid(void) { return 0; }
uid_t geteuid(void) { return 0; }
gid_t getgid(void) { return 0; }
gid_t getegid(void) { return 0; }
long sysconf(int n) { if (n == _SC_PAGESIZE) return 4096; return 1; }
int getpagesize(void) { return 4096; }
int getopt(int argc, char *const argv[], const char *opt) { (void)argc; (void)argv; (void)opt; return -1; }
int open(const char *p, int f, ...) { (void)p; (void)f; return -1; }
int openat(int d, const char *p, int f, ...) { (void)d; (void)p; (void)f; return -1; }
int creat(const char *p, mode_t m) { (void)p; (void)m; return -1; }
int fcntl(int fd, int c, ...) { (void)fd; (void)c; return -1; }
int stat(const char *p, struct stat *st) { (void)p; (void)st; return -1; }
int fstat(int fd, struct stat *st) { (void)fd; (void)st; return -1; }
int lstat(const char *p, struct stat *st) { (void)p; (void)st; return -1; }
int fstatat(int d, const char *p, struct stat *st, int f) { (void)d; (void)p; (void)st; (void)f; return -1; }
int mkdir(const char *p, mode_t m) { (void)p; (void)m; return -1; }
int chmod(const char *p, mode_t m) { (void)p; (void)m; return -1; }
int fchmod(int fd, mode_t m) { (void)fd; (void)m; return -1; }
mode_t umask(mode_t m) { (void)m; return 022; }
int utimensat(int d, const char *p, const struct timespec t[2], int f) { (void)d; (void)p; (void)t; (void)f; return -1; }
int futimens(int fd, const struct timespec t[2]) { (void)fd; (void)t; return -1; }
DIR *opendir(const char *n) { (void)n; return NULL; }
struct dirent *readdir(DIR *d) { (void)d; return NULL; }
int closedir(DIR *d) { (void)d; return 0; }
void rewinddir(DIR *d) { (void)d; }
void *mmap(void *a, size_t l, int p, int f, int fd, off_t o) { (void)a; (void)l; (void)p; (void)f; (void)fd; (void)o; return MAP_FAILED; }
int munmap(void *a, size_t l) { (void)a; (void)l; return 0; }
int mprotect(void *a, size_t l, int p) { (void)a; (void)l; (void)p; return 0; }
pid_t wait(int *w) { (void)w; return -1; }
pid_t waitpid(pid_t p, int *w, int o) { (void)p; (void)w; (void)o; return -1; }
sighandler_t signal(int s, sighandler_t h) { (void)s; (void)h; return SIG_DFL; }
int raise(int s) { (void)s; return 0; }
int kill(pid_t p, int s) { (void)p; (void)s; return -1; }
int sigaction(int s, const struct sigaction *a, struct sigaction *o) { (void)s; (void)a; (void)o; return -1; }
int sigprocmask(int h, const sigset_t *s, sigset_t *o) { (void)h; (void)s; (void)o; return 0; }
int sigemptyset(sigset_t *s) { *s = 0; return 0; }
int sigfillset(sigset_t *s) { *s = ~0ULL; return 0; }
int sigaddset(sigset_t *s, int n) { *s |= (1ULL << n); return 0; }
int sigdelset(sigset_t *s, int n) { *s &= ~(1ULL << n); return 0; }
int sigismember(const sigset_t *s, int n) { return (*s & (1ULL << n)) != 0; }
int ioctl(int fd, unsigned long r, ...) { (void)fd; (void)r; return -1; }
ssize_t readv(int fd, const struct iovec *i, int c) { (void)fd; (void)i; (void)c; return -1; }
ssize_t writev(int fd, const struct iovec *i, int c) { (void)fd; (void)i; (void)c; return -1; }
int uname(struct utsname *b) { if (b) { memset(b, 0, sizeof(*b)); strcpy(b->sysname, "Tsukasa"); strcpy(b->machine, "x86_64"); } return 0; }
int poll(struct pollfd *f, nfds_t n, int t) { (void)f; (void)n; (void)t; return 0; }
void *dlopen(const char *f, int fl) { (void)f; (void)fl; return NULL; }
int dlclose(void *h) { (void)h; return 0; }
void *dlsym(void *h, const char *s) { (void)h; (void)s; return NULL; }
char *dlerror(void) { return (char *)"stub"; }
int dladdr(const void *a, Dl_info *i) { (void)a; (void)i; return 0; }
int dl_iterate_phdr(int (*cb)(struct dl_phdr_info *, size_t, void *), void *d) { (void)cb; (void)d; return 0; }
int setjmp(jmp_buf env) { (void)env; return 0; }
_Noreturn void longjmp(jmp_buf env, int val) { (void)env; (void)val; abort(); }

int unlinkat(int dirfd, const char *path, int flags)
{
    (void)dirfd;
    (void)path;
    (void)flags;
    errno = ENOSYS;
    return -1;
}

int fchmodat(int dirfd, const char *path, mode_t mode, int flags)
{
    (void)dirfd;
    (void)path;
    (void)mode;
    (void)flags;
    errno = ENOSYS;
    return -1;
}

long pathconf(const char *path, int name)
{
    (void)path;
    (void)name;
    errno = ENOSYS;
    return -1;
}

DIR *fdopendir(int fd)
{
    (void)fd;
    errno = ENOSYS;
    return NULL;
}

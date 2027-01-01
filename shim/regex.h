/* driconf application matching by regex is unavailable: nothing matches. SPDX-License-Identifier: MIT */
#ifndef APR_REGEX_H
#define APR_REGEX_H
typedef struct { int unused; } regex_t;
#define REG_EXTENDED 1
#define REG_NOSUB 2
#define REG_NOMATCH 1
static inline int regcomp(regex_t *r, const char *p, int f) { (void)r; (void)p; (void)f; return REG_NOMATCH; }
static inline int regexec(const regex_t *r, const char *s, unsigned long long n, void *m, int f)
{ (void)r; (void)s; (void)n; (void)m; (void)f; return REG_NOMATCH; }
static inline void regfree(regex_t *r) { (void)r; }
#endif
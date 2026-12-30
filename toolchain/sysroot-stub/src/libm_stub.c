/*
 * Project Tsukasa - Standalone Stub Math Library for Cross-Toolchain Bootstrap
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

#include <math.h>

#define STUB_FN_1D(name) \
    double name(double x) { return x; } \
    float name##f(float x) { return x; } \
    long double name##l(long double x) { return x; }

#define STUB_FN_2D(name) \
    double name(double x, double y) { (void)y; return x; } \
    float name##f(float x, float y) { (void)y; return x; } \
    long double name##l(long double x, long double y) { (void)y; return x; }

STUB_FN_1D(acos)
STUB_FN_1D(asin)
STUB_FN_1D(atan)
STUB_FN_2D(atan2)
STUB_FN_1D(cos)
STUB_FN_1D(sin)
STUB_FN_1D(tan)
STUB_FN_1D(acosh)
STUB_FN_1D(asinh)
STUB_FN_1D(atanh)
STUB_FN_1D(cosh)
STUB_FN_1D(sinh)
STUB_FN_1D(tanh)
STUB_FN_1D(exp)
STUB_FN_1D(exp2)
STUB_FN_1D(expm1)
STUB_FN_1D(log)
STUB_FN_1D(log10)
STUB_FN_1D(log1p)
STUB_FN_1D(log2)
STUB_FN_1D(logb)
STUB_FN_1D(cbrt)
STUB_FN_1D(fabs)
STUB_FN_2D(hypot)
STUB_FN_2D(pow)
STUB_FN_1D(sqrt)
STUB_FN_1D(erf)
STUB_FN_1D(erfc)
STUB_FN_1D(lgamma)
STUB_FN_1D(tgamma)
STUB_FN_1D(ceil)
STUB_FN_1D(floor)
STUB_FN_1D(nearbyint)
STUB_FN_1D(rint)
STUB_FN_1D(round)
STUB_FN_1D(trunc)
STUB_FN_2D(fmod)
STUB_FN_2D(remainder)
STUB_FN_2D(copysign)
STUB_FN_2D(nextafter)
STUB_FN_2D(fdim)
STUB_FN_2D(fmax)
STUB_FN_2D(fmin)

double frexp(double x, int *e) { if (e) *e = 0; return x; }
float frexpf(float x, int *e) { if (e) *e = 0; return x; }
long double frexpl(long double x, int *e) { if (e) *e = 0; return x; }
int ilogb(double x) { (void)x; return 0; }
int ilogbf(float x) { (void)x; return 0; }
int ilogbl(long double x) { (void)x; return 0; }
double ldexp(double x, int e) { (void)e; return x; }
float ldexpf(float x, int e) { (void)e; return x; }
long double ldexpl(long double x, int e) { (void)e; return x; }
double modf(double x, double *ip) { if (ip) *ip = 0.0; return x; }
float modff(float x, float *ip) { if (ip) *ip = 0.0f; return x; }
long double modfl(long double x, long double *ip) { if (ip) *ip = 0.0L; return x; }
double scalbn(double x, int n) { (void)n; return x; }
float scalbnf(float x, int n) { (void)n; return x; }
long double scalbnl(long double x, int n) { (void)n; return x; }
double scalbln(double x, long n) { (void)n; return x; }
float scalblnf(float x, long n) { (void)n; return x; }
long double scalblnl(long double x, long n) { (void)n; return x; }
long lrint(double x) { return (long)x; }
long lrintf(float x) { return (long)x; }
long lrintl(long double x) { return (long)x; }
long long llrint(double x) { return (long long)x; }
long long llrintf(float x) { return (long long)x; }
long long llrintl(long double x) { return (long long)x; }
long lround(double x) { return (long)x; }
long lroundf(float x) { return (long)x; }
long lroundl(long double x) { return (long)x; }
long long llround(double x) { return (long long)x; }
long long llroundf(float x) { return (long long)x; }
long long llroundl(long double x) { return (long long)x; }
double remquo(double x, double y, int *q) { (void)y; if (q) *q = 0; return x; }
float remquof(float x, float y, int *q) { (void)y; if (q) *q = 0; return x; }
long double remquol(long double x, long double y, int *q) { (void)y; if (q) *q = 0; return x; }
double nan(const char *t) { (void)t; return 0.0; }
float nanf(const char *t) { (void)t; return 0.0f; }
long double nanl(const char *t) { (void)t; return 0.0L; }
double nexttoward(double x, long double y) { (void)y; return x; }
float nexttowardf(float x, long double y) { (void)y; return x; }
long double nexttowardl(long double x, long double y) { (void)y; return x; }
double fma(double x, double y, double z) { return x * y + z; }
float fmaf(float x, float y, float z) { return x * y + z; }
long double fmal(long double x, long double y, long double z) { return x * y + z; }

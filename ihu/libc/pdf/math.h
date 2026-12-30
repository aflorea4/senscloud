/* math.h for MuPDF on the unit, whose own mathematics take their numbers in other registers. Made in libc.c. */
#ifndef SC_MATH_H
#define SC_MATH_H
#define M_PI 3.14159265358979323846
#define M_SQRT2 1.41421356237309504880
#define M_LN2 0.69314718055994530942
#define HUGE_VAL __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
double floor(double), ceil(double), fmod(double, double), sin(double), cos(double), tan(double), atan(double), atan2(double, double), asin(double), acos(double);
double exp(double), log(double), log2(double), log10(double), pow(double, double), ldexp(double, int), frexp(double, int *), modf(double, double *), sqrt(double);
float sqrtf(float);
static inline double fabs(double a) { return __builtin_fabs(a); }
static inline float fabsf(float a) { return __builtin_fabsf(a); }
#define ONE(name) static inline float name##f(float a) { return (float)name((double)a); }
ONE(floor) ONE(ceil) ONE(sin) ONE(cos) ONE(tan) ONE(atan) ONE(asin) ONE(acos) ONE(exp) ONE(log) ONE(log2) ONE(log10)
#undef ONE
static inline float fmodf(float a, float b) { return (float)fmod(a, b); }
static inline float powf(float a, float b) { return (float)pow(a, b); }
static inline float atan2f(float a, float b) { return (float)atan2(a, b); }
static inline float hypotf(float a, float b) { return (float)sqrt((double)a * a + (double)b * b); }
static inline double hypot(double a, double b) { return sqrt(a * a + b * b); }
static inline double trunc(double a) { return a < 0 ? ceil(a) : floor(a); }
static inline double round(double a) { return a < 0 ? ceil(a - 0.5) : floor(a + 0.5); }
static inline float roundf(float a) { return (float)round(a); }
static inline float truncf(float a) { return (float)trunc(a); }
static inline float ldexpf(float a, int e) { return (float)ldexp(a, e); }
static inline float fminf(float a, float b) { return a < b ? a : b; }
static inline float fmaxf(float a, float b) { return a > b ? a : b; }
static inline double fmin(double a, double b) { return a < b ? a : b; }
static inline double fmax(double a, double b) { return a > b ? a : b; }
#endif

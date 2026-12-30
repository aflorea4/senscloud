/* setjmp.h for MuPDF on the unit: jump.s. Its registers r4-r11, sp, lr and d8-d15. */
#ifndef SC_SETJMP_H
#define SC_SETJMP_H
typedef long long jmp_buf[14];
__attribute__((returns_twice)) int sc_setjmp(jmp_buf b);
__attribute__((noreturn)) void sc_longjmp(jmp_buf b, int v);
#define setjmp sc_setjmp
#define longjmp sc_longjmp
#endif

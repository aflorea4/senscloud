#ifndef SC_SYS_STAT_H
#define SC_SYS_STAT_H
#define S_IFDIR 0040000
struct stat { int st_mode; long long st_size, st_mtime, st_ctime; };
#define stat(n, s) (-1)
#define mkdir(n, m) (-1)
#endif

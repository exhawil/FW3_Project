#pragma once
// MSVC adapter for the Android payload tests. The temporary files are binary.
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
inline int fsync(int fd) { return _commit(fd); }
inline int ftruncate(int fd, long long size) { return _chsize_s(fd,size) ? -1 : 0; }
struct TestFileStat {
    long long st_size{}, st_dev{}, st_ino{};
    unsigned short st_mode{};
    struct {long long tv_sec{},tv_nsec{};} st_mtim, st_ctim;
};
inline int test_fstat(int fd, TestFileStat* out) {
    struct _stat64 info{};
    if (_fstat64(fd,&info)) return -1;
    *out={info.st_size,info.st_dev,info.st_ino,info.st_mode,{info.st_mtime,0},{info.st_ctime,0}};
    return 0;
}
#define stat TestFileStat
#define fstat test_fstat
#define S_ISREG(mode) (((mode) & _S_IFMT) == _S_IFREG)

// Simulate a document provider which can be read only from the beginning.
inline thread_local bool noSeek;
inline long test_seek(int fd,long offset,int origin) {
    if (noSeek) { errno=ESPIPE; return -1; }
    return _lseek(fd,offset,origin);
}
#define lseek test_seek

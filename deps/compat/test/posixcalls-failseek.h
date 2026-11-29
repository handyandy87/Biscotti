/*
 * Put in front of posixcalls.c for posixcalls-test, so the test can make one of its seeks fail.
 */

#include <sys/types.h>

off_t failseek_lseek(int fd, off_t offset, int whence);

#define lseek failseek_lseek

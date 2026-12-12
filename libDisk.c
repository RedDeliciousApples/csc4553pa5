#define _POSIX_C_SOURCE 200809L

#include "libDisk.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

int openDisk(char *filename, int nBytes)
{
    int disk;
    struct stat diskInfo;

    if (filename == NULL || nBytes < 0)
        return -1;

    if (nBytes == 0) {
        disk = open(filename, O_RDWR);
        if (disk < 0)
            return -1;

        if (fstat(disk, &diskInfo) < 0 || !S_ISREG(diskInfo.st_mode) ||
            diskInfo.st_size < BLOCKSIZE ||
            diskInfo.st_size % BLOCKSIZE != 0) {
            close(disk);
            return -1;
        }

        return disk;
    }

    nBytes -= nBytes % BLOCKSIZE;
    if (nBytes < BLOCKSIZE)
        return -1;

    disk = open(filename, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (disk < 0)
        return -1;

    if (ftruncate(disk, nBytes) < 0 ||
        fstat(disk, &diskInfo) < 0 || !S_ISREG(diskInfo.st_mode)) {
        close(disk);
        return -1;
    }

    return disk;
}

int closeDisk(int disk)
{
    if (disk < 0)
        return -1;
    return close(disk);
}

int readBlock(int disk, int bNum, void *block)
{
    struct stat diskInfo;

    if (disk < 0 || bNum < 0 || block == NULL)
        return -1;

    if (fstat(disk, &diskInfo) < 0 || !S_ISREG(diskInfo.st_mode) ||
        (off_t)bNum >= diskInfo.st_size / BLOCKSIZE)
        return -1;

    off_t offset = (off_t)bNum * BLOCKSIZE;
    if (lseek(disk, offset, SEEK_SET) < 0)
        return -1;

    ssize_t bytesRead = read(disk, block, BLOCKSIZE);
    if (bytesRead != BLOCKSIZE)
        return -1;

    return 0;
}

int writeBlock(int disk, int bNum, void *block)
{
    struct stat diskInfo;

    if (disk < 0 || bNum < 0 || block == NULL)
        return -1;

    if (fstat(disk, &diskInfo) < 0 || !S_ISREG(diskInfo.st_mode) ||
        (off_t)bNum >= diskInfo.st_size / BLOCKSIZE)
        return -1;

    off_t offset = (off_t)bNum * BLOCKSIZE;
    if (lseek(disk, offset, SEEK_SET) < 0)
        return -1;

    ssize_t bytesWritten = write(disk, block, BLOCKSIZE);
    if (bytesWritten != BLOCKSIZE)
        return -1;

    return 0;
}
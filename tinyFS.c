#include "tinyFS.h"
//need block struct somehwere
int mountedDisk = -1; //tracks currently mounted disk
FileTableEntry fileTable[MAX_OPEN_FILES] = {0};
int filePointer[MAX_OPEN_FILES] = {0};
int tfs_mkfs(char *filename, int nBytes){
    int disk = openDisk(filename, nBytes);

    if (disk < 0)
        return -1; 


    //init to 0x00 for all blocks
    for (int i = 0; i < nBytes / BLOCKSIZE; i++) {
        char block[BLOCKSIZE];
        memset(block, 0x00, BLOCKSIZE);
        if (writeBlock(disk, i, block) < 0)
            return -1;
    }
    
    //set magic number for each block
    for (int i = 0; i < nBytes / BLOCKSIZE; i++) {
        char block[BLOCKSIZE];
        if (readBlock(disk, i, block) < 0)
            return -1;
        block[1] = MAGIC_NUMBER;
        if (writeBlock(disk, i, block) < 0)
            return -1;
    }
    //close disk
    if (closeDisk(disk) < 0)
        return -1;

    return 0;
}

int tfs_mount(char *diskname){
    
    int disk = openDisk(diskname, 0);
    if (disk < 0)
        return -1;

    char block[BLOCKSIZE];
    if (readBlock(disk, 0, block) < 0) {
        closeDisk(disk);
        return -1;
    }
    //check if filesystem is correct type
    if (block[1] != MAGIC_NUMBER) {
        closeDisk(disk);
        return -1;
    }

    //disk is successfully mounted
    mountedDisk = disk; // set the global mounted disk variable
    return 0;
}
int tfs_unmount(void){
    //unmount the currently mounted disk
    extern int mountedDisk;
    if (mountedDisk < 0)
        return -1;
    if (closeDisk(mountedDisk) < 0)
        return -1;
    mountedDisk = -1;
    return 0;
}

fileDescriptor tfs_openFile(char *name){
    if (mountedDisk < 0)
        return -1;

    //create table entry for the file
    fileDescriptor fd = -1;
    //find an available slot in the file descriptor table
    for (int i = 0; i < MAX_OPEN_FILES; i++) {
        if (fileTable[i].inUse == 0) {
            fd = i;
            fileTable[i].inUse = 1;
            strncpy(fileTable[i].name, name, MAX_FILENAME_LENGTH);
            break;
        }
    }
    return fd;
}

int tfs_closeFile(fileDescriptor FD){
    if (mountedDisk < 0)
        return -1;

    if (FD < 0 || FD >= MAX_OPEN_FILES || fileTable[FD].inUse == 0)
        return -1;

    fileTable[FD].inUse = 0;
    memset(fileTable[FD].name, 0, MAX_FILENAME_LENGTH);
    filePointer[FD] = 0;
    return 0;
}

int tfs_writeFile(fileDescriptor FD,char *buffer, int size){
    if (mountedDisk < 0)
        return -1;

    if (FD < 0 || FD >= MAX_OPEN_FILES || fileTable[FD].inUse == 0)
        return -1;

    /*Writes buffer ‘buffer’ of size ‘size’, which represents an entire file’s content, to the file system. Previous content (if any) will be completely lost. Sets the file pointer to 0 (the start of file) when done. */

    //calculate the number of blocks needed to store the file
    int numBlocks = (size + BLOCKSIZE - 1) / BLOCKSIZE;
    for (int i = 0; i < numBlocks; i++) {
        char block[BLOCKSIZE];
        memset(block, 0x00, BLOCKSIZE);
        int bytesToWrite = (i == numBlocks - 1) ? (size % BLOCKSIZE) : BLOCKSIZE;
        if (bytesToWrite == 0) bytesToWrite = BLOCKSIZE;
        memcpy(block, buffer + i * BLOCKSIZE, bytesToWrite);
        if (writeBlock(mountedDisk, i, block) < 0)
            return -1;
    }
    
    //reset file pointer
    filePointer[FD] = 0;

    return 0;
}

int tfs_deleteFile(fileDescriptor FD){
    if (mountedDisk < 0)
        return -1;

    if (FD < 0 || FD >= MAX_OPEN_FILES || fileTable[FD].inUse == 0)
        return -1;

    // Mark the file as not in use
    fileTable[FD].inUse = 0;
    memset(fileTable[FD].name, 0, MAX_FILENAME_LENGTH);
    filePointer[FD] = 0;

    //TODO: mark block as free, after implementing that
    return 0;
}

int tfs_readByte(fileDescriptor FD, char *buffer){
    if (mountedDisk < 0)
        return -1;

    if (FD < 0 || FD >= MAX_OPEN_FILES || fileTable[FD].inUse == 0)
        return -1;

    int blockNum = filePointer[FD] / BLOCKSIZE;
    int offset = filePointer[FD] % BLOCKSIZE;
    char block[BLOCKSIZE];
    if (readBlock(mountedDisk, blockNum, block) < 0)
        return -1;

    *buffer = block[offset];
    filePointer[FD]++;
    return 0;
}
//move the file pointer to the specified offset within the file (absolute positioning)
int tfs_seek(fileDescriptor FD, int offset){
    if (mountedDisk < 0)
        return -1;

    if (FD < 0 || FD >= MAX_OPEN_FILES || fileTable[FD].inUse == 0)
        return -1;

    if (offset < 0)
        return -1;

    filePointer[FD] = offset;
    return 0;
}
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
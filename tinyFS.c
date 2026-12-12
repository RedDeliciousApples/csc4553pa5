#include "tinyFS.h"
//need block struct somehwere
int mountedDisk = -1; //tracks currently mounted disk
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
    //assuming we have a global variable for the mounted disk
    extern int mountedDisk;
    if (mountedDisk < 0)
        return -1;
    if (closeDisk(mountedDisk) < 0)
        return -1;
    mountedDisk = -1;
    return 0;
}
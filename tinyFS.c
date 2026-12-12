#include "tinyFS.h"
//need block struct somehwere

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
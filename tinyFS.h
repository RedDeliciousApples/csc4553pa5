#ifndef TINYFS_H
#define TINYFS_H

#include "libDisk.h"
#include "tinyFS_errno.h"

#define MAGIC_NUMBER 0x44

typedef struct {
    int inUse;
    int inodeBlock;
    char name[11];
} FileTableEntry;

extern FileTableEntry fileTable[256];
extern int mountedDisk; // tracks the currently mounted disk
extern int filePointer[256]; // tracks the current file pointer for each open file

typedef int fileDescriptor; 

int tfs_mkfs(char *filename, int nBytes, const char *password);
 

int tfs_mount(char *diskname, const char *password);
int tfs_unmount(void); 
 
fileDescriptor tfs_openFile(char *name); 

int tfs_closeFile(fileDescriptor FD); 
 

int tfs_writeFile(fileDescriptor FD,char *buffer, int size); 
 

int tfs_deleteFile(fileDescriptor FD); 
 
int tfs_readByte(fileDescriptor FD, char *buffer); 
 

int tfs_seek(fileDescriptor FD, int offset); 


//extended interface functions
int tfs_displayFragments(); 

int tfs_defrag(); 
int tfs_rename(fileDescriptor FD, char* newName); 
int tfs_readdir(); 
#endif
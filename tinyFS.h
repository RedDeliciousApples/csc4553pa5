#include "libDisk.h"
#ifndef TINYFS_H
#define TINYFS_H
static const int MAGIC_NUMBER = 0x44; //on the second byte of every block
#define MAX_OPEN_FILES 256
#define MAX_FILENAME_LENGTH 128

typedef struct {
    int inUse;
    char name[MAX_FILENAME_LENGTH];
} FileTableEntry;

extern FileTableEntry fileTable[MAX_OPEN_FILES];
extern int mountedDisk; // tracks the currently mounted disk
extern int filePointer[MAX_OPEN_FILES]; // tracks the current file pointer for each open file
/* use as a special type to keep track of files */ 	 
typedef int fileDescriptor; 
/* Makes a blank TinyFS file system of size nBytes on the unix file specified by ‘filename’. This function should use the emulated disk library to open the specified unix file, and upon success, format the file to be a mountable disk. This includes initializing all data to 0x00, setting magic numbers, initializing and writing the superblock and free blocks. Must return a specified success/error code. */ 
int tfs_mkfs(char *filename, int nBytes); 
 
/* tfs_mount(char *diskname) “mounts” a TinyFS file system located within ‘diskname’. tfs_unmount(void) “unmounts” the currently mounted file system. As part of the mount operation, tfs_mount should verify the file system is the correct type. In TinyFS, only one file system may be mounted at a time. Use tfs_unmount to cleanly unmount the currently mounted file system. Must return a specified success/error code. */ 
int tfs_mount(char *diskname); 
int tfs_unmount(void); 
 
/* Creates or Opens a file for reading and writing on the currently mounted file system. Creates a dynamic resource table entry for the file, and returns a file descriptor (integer) that can be used to reference this entry while the filesystem is mounted. */ 
fileDescriptor tfs_openFile(char *name); 
 
/* Closes the file, de-allocates all system resources, and removes table entry */ 
int tfs_closeFile(fileDescriptor FD); 
 
/* Writes buffer ‘buffer’ of size ‘size’, which represents an entire file’s content, to the file system. Previous content (if any) will be completely lost. Sets the file pointer to 0 (the start of file) when done. Returns success/error codes. */ 
int tfs_writeFile(fileDescriptor FD,char *buffer, int size); 
 
/* deletes a file and marks its blocks as free on disk. */ 
int tfs_deleteFile(fileDescriptor FD); 
 
/* reads one byte from the file and copies it to buffer, using the current file pointer location and incrementing it by one upon success. If the file pointer is already past the end of the file then tfs_readByte() should return an error and not increment the file pointer. */ 
int tfs_readByte(fileDescriptor FD, char *buffer); 
 
/* change the file pointer location to offset (absolute). Returns success/error codes.*/ 
int tfs_seek(fileDescriptor FD, int offset); 


//extended interface functions
int tfs_displayFragments(); /* this function allows the user to see a map of all blocks with the non-free blocks clearly designated. You can return this as a linked list or a bit map which you can use to display the map with */ 

int tfs_defrag(); /* moves blocks such that all free blocks are contiguous at the end of the disk. This should be verifiable with the tfs_displayFraments() function */ 

int tfs_rename(fileDescriptor FD, char* newName); /* Renames a file.  New name should be passed in. File has to be open. */ 

int tfs_readdir(); /* lists all the files and directories on the disk, print the list to stdout -- Note: if you don’t have hierarchical directories, this just reads the root directory aka “all files” */ 

#endif
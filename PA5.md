# Programming Assignment 5

# Simple File System and Disk Emulator	 
 
In this assignment, you will be implementing a simple file system, mounted on a single UNIX file that emulates the disk. 


## 1. Disk Emulator
The first part of the assignment is to build a **disk emulator**, or more generically a block device emulator. You will implement an emulator that will accomplish basic block operations, like the kind supported by block devices (e.g. hard disk drives), on a regular Unix file.  
 
### 1.1. libDisk interface functions 

The emulator is a library of three functions that operate on a regular UNIX file. The necessary functions are: `openDisk()`, `readBlock()`, `writeBlock()`. There is also a single piece of data that is required: `BLOCKSIZE`, the size of a disk block in bytes. This should be **statically defined to 256 bytes using a macro** (see below). All IO done to the emulated disk must be block aligned to `BLOCKSIZE`, meaning that the disk assumes the buffers passed in `readBlock()` and `writeBlock()` are exactly `BLOCKSIZE` bytes large. If they are not, the behavior is undefined. 
 
```c
/* This functions opens a regular UNIX file and designates the first nBytes of it as space for the emulated disk. If nBytes is not exactly a multiple of BLOCKSIZE then the disk size will be the closest multiple of BLOCKSIZE that is lower than nByte (but greater than 0) If nBytes is less than BLOCKSIZE failure should be returned. If nBytes > BLOCKSIZE and there is already a file by the given filename, that file’s content may be overwritten. If nBytes is 0, an existing disk is opened, and the content must not be overwritten in this function. There is no requirement to maintain integrity of any file content beyond nBytes. The return value is negative on failure or a disk number on success. */ 
int openDisk(char *filename, int nBytes); 
int closeDisk(int disk); /* self explanatory */ 
 
/* readBlock() reads an entire block of BLOCKSIZE bytes from the open disk (identified by ‘disk’) and copies the result into a local buffer (must be at least of BLOCKSIZE bytes). The bNum is a logical block number, which must be translated into a byte offset within the disk. The translation from logical to physical block is straightforward: bNum=0 is the very first byte of the file. bNum=1 is BLOCKSIZE bytes into the disk, bNum=n is n*BLOCKSIZE bytes into the disk. On success, it returns 0. -1 or smaller is returned if disk is not available (hasn’t been opened) or any other failures. You must define your own error code system. */ 
int readBlock(int disk, int bNum, void *block); 
 
/* writeBlock() takes disk number ‘disk’ and logical block number ‘bNum’ and writes the content of the buffer ‘block’ to that location. ‘block’ must be a buffer of BLOCKSIZE bytes long. Just as in readBlock(), writeBlock() must translate the logical block bNum to the correct byte position in the file. On success, it returns 0. -1 or smaller is returned if disk is not available (i.e. hasn’t been opened) or any other failures. You must define your own error code system. */ 
int writeBlock(int disk, int bNum, void *block); 
```

## 2. Simple File System

This simple file system does not support a hierarchical namespace, i.e. there are no directories beyond the root directory, and all the files are in a flat namespace.  

### 2.1. Block Types

The disk blocks may be any of these types: 

| Block name | Block code | Description (not exhaustive) | Number possible | Size (bytes) |
| --- | --- | --- | --- | --- |
| Superblock | 1 | Must contain the magic number, pointer to root inode, and the free block-list implementation | 1 | 256 |
| Inode | 2 | Must contain the name of the file, the file size, and a data block indexing implementation | Many | 256 |
| File extent (data) | 3 | Contains file content, possibly also the block number of the inode block | Many | 256 |
| Free | 4 | Is ready for future writes | Many | 256 |

#### 2.1.1. superblock 
The superblock stores **metadata about the file system and is always stored at logical block 0**. The block contains three different pieces of information. 
1) It specifies the “magic number,” used for detecting when the disk is not of the correct format.  For TinyFS, that number is 0x44, and it is to be found exactly on the second byte of every block.  
2) It contains the block number of the root inode (for directory-based file systems). 
3) It contains a pointer to the list of free blocks, or some other way to manage free blocks. How you implement the free block list is up to you, but it might be done, for example, by having a pointer to the first free block in a chain of free blocks, or by implementing a bit vector and storing it directly within the superblock. 

#### 2.1.2. inode 
An inode block keeps tracks of **metadata for each file within TinyFS**. In real file systems, this is typically ownership (user, group), file type, creation time, access time, etc. For TinyFS core only the file’s name and size is required. You must support names up to 10 alphanumeric characters (not including a NULL terminator), and no longer. For example: “file123456”, “file1” or “f”. 
 
For inode blocks, you must design where and how to store the file metadata. This includes how you index the data blocks (file extents) that correspond to the inode. Here again, there are many possible implementations, including a linked list of blocks, direct indexing, multi-level indexing, or even [content-based addressing](http://en.wikipedia.org/wiki/Content-addressable_storage). 

#### 2.1.3. file extent 
A file extent block is a **fixed sized block that contains file data and (optionally) a pointer to the next data block**. If the file extent is the last (or only) block, the remaining bytes and the pointer should be set to 0x00.

#### 2.1.4. free block 
Free blocks are empty and available for writing. But just as any other block, they have to have the required bytes 0 and 1 (see below). Once again, you have many options for managing your free block list. For example, you may choose to use the link field (found at byte 2) to form a chain of free blocks. 

### 2.2. Block storage format 
The following bytes are defined for all blocks: Bytes 0 and 1 must be formatted as specified. A suggestion for bytes 2 has been made for you to use it to store the address of another block which acts like a link in a chain, but is optional. If you do not use it as a link, you must leave it blank. Block 3 must be left blank as well.

| Byte | Content | Byte | Content |
| --- | --- | --- | --- |
| 0 | [block type = 1\|2\|3\|4] | 1 | 0x44 |
| 2 | [(optional) address of another block] | 3 | [empty] |
| 4 | [file byte of data starts] | 5 | [second byte of data] |
| 6 | [third byte of data] | 7 | ... |


### 2.3. TinyFS core interface functions: 
Nine API functions are needed to implement the TinyFS interface.  

```c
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
 
In your tinyFS.h file, you must also include the following definitions: 
 
/* The default size of the disk and file system block */ 
#define BLOCKSIZE 256 
/* Your program should use a 10240 Byte disk size giving you 40 blocks total. This is a default size. You must be able to support different possible values */ 
#define DEFAULT_DISK_SIZE 10240  
/* use this name for a default emulated disk file name */
#define DEFAULT_DISK_NAME “tinyFSDisk” 
/* use as a special type to keep track of files */ 	 
typedef int fileDescriptor; 
```

### 2.4. Error Codes 
You must specify a set of unified error codes returned by your TinyFS interfaces. All error codes must be negative integers (-1 or lower), but it is up to you to assign specific meaning to each. Error codes must be informational only, and not used as status in subsequent conditionals. Create a file called `tinyFS_errno.h` and implement the codes as a set of statically defined macros. Take a look at man 3 errno on the UNIX machines for examples of the types of errors you might catch and report. 

### 2.5. TinyFS additional interface functions (required):

#### 2.5.1. Fragmentation info and defragmentation
```c
tfs_displayFragments() /* this function allows the user to see a map of all blocks with the non-free blocks clearly designated. You can return this as a linked list or a bit map which you can use to display the map with */ 

tfs_defrag() /* moves blocks such that all free blocks are contiguous at the end of the disk. This should be verifiable with the tfs_displayFraments() function */ 
```

### 2.5.2. File renaming
```c
tfs_rename(fileDescriptor FD, char* newName) /* Renames a file.  New name should be passed in. File has to be open. */ 
```
#### 2.5.3. Directory listing
```c
tfs_readdir() /* lists all the files and directories on the disk, print the list to stdout -- Note: if you don’t have hierarchical directories, this just reads the root directory aka “all files” */ 
```

### 2.6. Extra credit (20% - choose one from below)

#### 2.6.1. Hierarchical directories
Support hierarchical directories by creating a root directory link in the superblock and re-designing the inode block, so that it can indicate a directory (same name requirements as a file). Use absolute paths for all files and directories. 
```c 
tfs_createDir(char *dirName) /* creates a directory, name could contain a “/”-delimited path) */ 
tfs_removeDir(char *dirName) /* deletes empty directory */ 
tfs_removeAll(char *dirName) /* recursively remove dirName and any file and directories under it. Special “/” token may be used to indicate root dir. */ 
tfs_openFile(): modify so that it supports directories as part of the file name. Return an error if any directory in the path does not exist. It must maintain backwards compatibility. 
```

#### 2.6.2. Full-disk encryption
All data and metadata should be encrypted using a semantically [secure block cipher](http://en.wikipedia.org/wiki/Semantic_security) in a sensible mode of operation (e.g. CTR, CBC, or better XTS). This page on [disk encryption theory](http://en.wikipedia.org/wiki/Disk_encryption_theory) may be helpful. 
You may (and should) use a pre-existing cryptography library, such as OpenSSL for your core cryptographic operations. 
The key and data in memory may be unencrypted, but at rest data (data on disk) should always be encrypted. 
The key used to encrypt/decrypt data should be derived from a password given when you format the file system; you must use a [secure key derivation function](http://en.wikipedia.org/wiki/Key_derivation_function) (e.g. PBKDFv2, scrypt or bcrypt).  
Modify `tfs_mkfs()` to accept a password, and format and encrypt an initial TinyFS image. 
`tfs_mount()` should also be modified to take in the user’s password, “unlocking” the file system; all other TinyFS interfaces should remain unaltered. 

## 3. Demo Program
Write a demo program that includes your TinyFS interface to demonstrate the basic functionality of the required functions and your chosen additional functionality. You can display informative messages to the screen for the user to see how you demonstrate these. 


## 4. Resources

1. [Makefile](https://users.csc.calpoly.edu/~foaad/class/453/tfs_makefile) 
2. [Basic Disk Test](https://users.csc.calpoly.edu/~foaad/class/453/diskTest.c)
3. [Sample Demo](https://users.csc.calpoly.edu/~foaad/class/453/tfsTest.c), your demo should include all required (and optional extra credit) functionalities. 

## 5. Submission
1. You should submit all of your header, source files along with a makefile. Your program must compile and run on the department general use servers.
2. Your submission should include all three parts: the disk emulator, the simple file system and a demo file. 
2. Include a video running your demo file and explaining the output.

> **Source & Acknowledgment:** This assignment is reproduced from Professor Foaad Khosmood, Cal Poly Computer Science.	

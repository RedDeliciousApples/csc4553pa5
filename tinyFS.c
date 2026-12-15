#define _POSIX_C_SOURCE 200809L

#include "tinyFS.h"

#include <ctype.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/stat.h>
#include <string.h>

int mountedDisk = -1;
FileTableEntry fileTable[256] = {0};
int filePointer[256] = {0};
static int mountedBlockCount;

static int load_superblock(unsigned char *superblock);
static int read_inode(unsigned char blockNumber, unsigned char *inode);
static int count_typed_chain(unsigned char firstBlock, unsigned char type,
                             int *count);
static int validate_mounted_image(void);

//adds 16 bits to block at offset
static void put_u16(unsigned char *block, int offset, unsigned int value)
{
    block[offset] = (unsigned char)(value & 0xff);
    block[offset + 1] = (unsigned char)((value >> 8) & 0xff);
}

static unsigned int get_u16(const unsigned char *block, int offset)
{
    return (unsigned int)block[offset] |
           ((unsigned int)block[offset + 1] << 8);
}


static int count_free_blocks(int *count)
{
    unsigned char superblock[BLOCKSIZE];

    if (load_superblock(superblock) < 0)
        return -1;

    return count_typed_chain(superblock[7], 4, count);
}

static int valid_block_pointer(unsigned char blockNumber)
{
    return blockNumber == 0 || blockNumber < mountedBlockCount;
}

static int validate_mounted_image(void)
{
    unsigned char superblock[BLOCKSIZE];
    unsigned char current;
    int count;
    int visited = 0;

    if (load_superblock(superblock) < 0 ||
        count_typed_chain(superblock[6], 2, &count) < 0 ||
        count_typed_chain(superblock[7], 4, &count) < 0)
        return -1;

    current = superblock[6];
    while (current != 0) {
        unsigned char inode[BLOCKSIZE];

        if (visited >= mountedBlockCount || read_inode(current, inode) < 0 ||
            count_typed_chain(inode[17], 3, &count) < 0)
            return -1;

        current = inode[2];
        visited++;
    }

    for (int i = 1; i < mountedBlockCount; i++) {
        unsigned char block[BLOCKSIZE];

        if (readBlock(mountedDisk, i, block) < 0 ||
            block[1] != MAGIC_NUMBER ||
            (block[0] != 2 &&
             block[0] != 3 &&
             block[0] != 4) ||
            !valid_block_pointer(block[2]))
           return -1;

        if (block[0] == 2 &&
            !valid_block_pointer(block[17]))
            return -1;
    }

    return 0;
}

static int allocate_block(unsigned char *allocated)
{
  unsigned char superblock[BLOCKSIZE];
  unsigned char block[BLOCKSIZE];
  unsigned char blockNumber;

  if (load_superblock(superblock) < 0)
      return -1;

  blockNumber = superblock[7];
  if (blockNumber == 0 || !valid_block_pointer(blockNumber) ||
      readBlock(mountedDisk, blockNumber, block) < 0 ||
      block[0] != 4 ||
      block[1] != MAGIC_NUMBER ||
      !valid_block_pointer(block[2]))
      return -1;

  superblock[7] = block[2];
  if (writeBlock(mountedDisk, 0, superblock) < 0)
      return -1;

  *allocated = blockNumber;
  return 0;
}

static int make_name_field(const char *name,
                         unsigned char field[11])
{
  size_t length;

  if (name == NULL)
      return -1;

  length = strnlen(name, 11);
  if (length == 0 || length > 10)
      return -1;

  memset(field, 0, 11);
  for (size_t i = 0; i < length; i++) {
      if (!isalnum((unsigned char)name[i]))
          return -1;
  }
  memcpy(field, name, length);
  return 0;
}

static int find_inode(const unsigned char name[11],
                    unsigned char *inodeNumber, unsigned char *inode)
{
  unsigned char superblock[BLOCKSIZE];
  unsigned char current;
  int visited = 0;

  if (load_superblock(superblock) < 0)
      return -1;

  current = superblock[6];
  while (current != 0) {
      if (visited >= mountedBlockCount ||
          read_inode(current, inode) < 0)
          return -1;

      if (memcmp(&inode[4], name, 11) == 0) {
          *inodeNumber = current;
          return 1;
      }

      current = inode[2];
      visited++;
  }

  return 0;
}

static int release_block(unsigned char blockNumber)
{
  unsigned char superblock[BLOCKSIZE];
  unsigned char block[BLOCKSIZE];

  if (blockNumber == 0 || !valid_block_pointer(blockNumber) ||
      load_superblock(superblock) < 0 ||
      readBlock(mountedDisk, blockNumber, block) < 0 ||
      block[1] != MAGIC_NUMBER ||
      block[0] == 4)
      return -1;

  memset(block, 0, BLOCKSIZE);
  block[0] = 4;
  block[1] = MAGIC_NUMBER;
  block[2] = superblock[7];
  if (writeBlock(mountedDisk, blockNumber, block) < 0)
      return -1;

  superblock[7] = blockNumber;
  return writeBlock(mountedDisk, 0, superblock);
}

static int free_chain(unsigned char firstBlock, unsigned char type)
{
  unsigned char current = firstBlock;
  int released = 0;

  while (current != 0) {
      unsigned char block[BLOCKSIZE];
      unsigned char next;

      if (!valid_block_pointer(current) || released >= mountedBlockCount ||
          readBlock(mountedDisk, current, block) < 0 ||
          block[0] != type ||
          block[1] != MAGIC_NUMBER ||
          !valid_block_pointer(block[2]))
          return -1;

      next = block[2];
      if (release_block(current) < 0)
          return -1;
      current = next;
      released++;
  }

  return 0;
}

int tfs_mkfs(char *filename, int nBytes)
{
    int disk;
    int blockCount;

    if (filename == NULL || nBytes < BLOCKSIZE)
        return -1;

    blockCount = nBytes / BLOCKSIZE;
    if (blockCount < 1 || blockCount > 256)
        return -1;

    disk = openDisk(filename, nBytes);
    if (disk < 0)
        return -1;

    for (int i = 0; i < blockCount; i++) {
        unsigned char block[BLOCKSIZE] = {0};

        block[0] = (unsigned char)(i == 0 ? 1 : 4);
        block[1] = MAGIC_NUMBER;

        if (i == 0) {
            put_u16(block, 4, (unsigned int)blockCount);
            block[6] = 0;
            block[7] =
                (unsigned char)(blockCount > 1 ? 1 : 0);
        } else {
            block[2] =
                (unsigned char)(i + 1 < blockCount ? i + 1 : 0);
        }

        if (writeBlock(disk, i, block) < 0) {
            closeDisk(disk);
            return -1;
        }
    }

    return closeDisk(disk) < 0 ? -1 : 0;
}

int tfs_mount(char *diskname)
{
    int disk;
    int blockCount;
    struct stat diskInfo;
    unsigned char superblock[BLOCKSIZE];

    if (mountedDisk >= 0 || diskname == NULL)
       return -1;

    disk = openDisk(diskname, 0);
     if (disk < 0)
         return -1;

      if (fstat(disk, &diskInfo) < 0 ||
      diskInfo.st_size % BLOCKSIZE != 0 ||
      diskInfo.st_size / BLOCKSIZE > 256 ||
      diskInfo.st_size / BLOCKSIZE < 1 ||
      readBlock(disk, 0, superblock) < 0 ||
      superblock[0] != 1 ||
      superblock[1] != MAGIC_NUMBER) {
      closeDisk(disk);
      return -1;
  }

  blockCount = (int)(diskInfo.st_size / BLOCKSIZE);
  if (get_u16(superblock, 4) !=
          (unsigned int)blockCount ||
      superblock[6] >= blockCount ||
      superblock[7] >= blockCount) {
         closeDisk(disk);
         return -1;
     }

    mountedDisk = disk;
    mountedBlockCount = blockCount;
    if (validate_mounted_image() < 0) {
         closeDisk(disk);
        mountedDisk = -1;
        mountedBlockCount = 0;
         return -1;
     }
    return 0;
}
 


fileDescriptor tfs_openFile(char *name)
{
    unsigned char nameField[11];
    unsigned char inodeNumber = 0;
    unsigned char inode[BLOCKSIZE];
    int descriptor = -1;
    int result;

    if (mountedDisk < 0 || make_name_field(name, nameField) < 0)
        return -1;

    for (int i = 0; i < 256; i++) {
        if (!fileTable[i].inUse) {
            descriptor = i;
            break;
        }
    }
    if (descriptor < 0)
        return -1;

    result = find_inode(nameField, &inodeNumber, inode);
    if (result < 0)
        return -1;

    if (result == 0) {
        unsigned char superblock[BLOCKSIZE];

        if (load_superblock(superblock) < 0 ||
            allocate_block(&inodeNumber) < 0 ||
            load_superblock(superblock) < 0)
            return -1;

        memset(inode, 0, sizeof(inode));
        inode[0] = 2;
        inode[1] = MAGIC_NUMBER;
        inode[2] = superblock[6];
        memcpy(&inode[4], nameField, 11);

        if (writeBlock(mountedDisk, inodeNumber, inode) < 0)
            return -1;

        superblock[6] = inodeNumber;
        if (writeBlock(mountedDisk, 0, superblock) < 0)
            return -1;
    }

    fileTable[descriptor].inUse = 1;
    fileTable[descriptor].inodeBlock = inodeNumber;
    memcpy(fileTable[descriptor].name, nameField, 11);
    filePointer[descriptor] = 0;
    return descriptor;
}

int tfs_closeFile(fileDescriptor FD)
{
    if (mountedDisk < 0 || FD < 0 || FD >= 256 ||
        !fileTable[FD].inUse)
        return -1;

    memset(&fileTable[FD], 0, sizeof(fileTable[FD]));
    filePointer[FD] = 0;
    return 0;
}

int tfs_writeFile(fileDescriptor FD, char *buffer, int size)
{
  unsigned char inode[BLOCKSIZE];
  unsigned char dataBlocks[256];
  int oldBlockCount;
  int freeBlockCount;
  int dataBlockCount;

  if (mountedDisk < 0 || FD < 0 || FD >= 256 ||
      !fileTable[FD].inUse || size < 0 || size > UINT16_MAX ||
      (size > 0 && buffer == NULL) ||
      read_inode((unsigned char)fileTable[FD].inodeBlock, inode) < 0)
         return -1;
 
  dataBlockCount = (size + BLOCKSIZE - 5) / (BLOCKSIZE - 4);
  if (dataBlockCount > mountedBlockCount - 2 ||
      count_typed_chain(inode[17], 3, &oldBlockCount) < 0 ||
      count_free_blocks(&freeBlockCount) < 0 ||
      dataBlockCount > freeBlockCount + oldBlockCount)
         return -1;
 
  if (free_chain(inode[17], 3) < 0)
      return -1;
 
  inode[17] = 0;
  put_u16(inode, 15, 0);
  if (writeBlock(mountedDisk, fileTable[FD].inodeBlock, inode) < 0)
      return -1;

  for (int i = 0; i < dataBlockCount; i++) {
      if (allocate_block(&dataBlocks[i]) < 0)
             return -1;
     }

  for (int i = 0; i < dataBlockCount; i++) {
      unsigned char block[BLOCKSIZE] = {0};
      int offset = i * (BLOCKSIZE - 4);
      int bytesToWrite = size - offset;

      if (bytesToWrite > (BLOCKSIZE - 4))
          bytesToWrite = (BLOCKSIZE - 4);

      block[0] = 3;
      block[1] = MAGIC_NUMBER;
      block[2] =
          (unsigned char)(i + 1 < dataBlockCount ? dataBlocks[i + 1] : 0);
      memcpy(&block[4], buffer + offset,
             (size_t)bytesToWrite);
      if (writeBlock(mountedDisk, dataBlocks[i], block) < 0)
          return -1;
  }

  inode[17] = (unsigned char)(dataBlockCount > 0 ? dataBlocks[0] : 0);
  put_u16(inode, 15, (unsigned int)size);
  if (writeBlock(mountedDisk, fileTable[FD].inodeBlock, inode) < 0)
      return -1;

  filePointer[FD] = 0;
     return 0;
 }

int tfs_deleteFile(fileDescriptor FD)
{
  unsigned char superblock[BLOCKSIZE];
  unsigned char inode[BLOCKSIZE];
  unsigned char inodeNumber;
  unsigned char current;
  unsigned char previous = 0;
  int visited = 0;

  if (mountedDisk < 0 || FD < 0 || FD >= 256 ||
      !fileTable[FD].inUse ||
      read_inode((unsigned char)fileTable[FD].inodeBlock, inode) < 0 ||
      load_superblock(superblock) < 0)
      return -1;

  inodeNumber = (unsigned char)fileTable[FD].inodeBlock;
  current = superblock[6];
  while (current != 0 && current != inodeNumber) {
      unsigned char previousInode[BLOCKSIZE];

      if (visited >= mountedBlockCount ||
          read_inode(current, previousInode) < 0)
          return -1;
      previous = current;
      current = previousInode[2];
      visited++;
  }
  if (current == 0)
         return -1;
 
  if (previous == 0) {
      superblock[6] = inode[2];
      if (writeBlock(mountedDisk, 0, superblock) < 0)
          return -1;
  } else {
      unsigned char previousInode[BLOCKSIZE];

      if (read_inode(previous, previousInode) < 0)
          return -1;
      previousInode[2] = inode[2];
      if (writeBlock(mountedDisk, previous, previousInode) < 0)
          return -1;
  }

  if (free_chain(inode[17], 3) < 0 ||
      release_block(inodeNumber) < 0)
         return -1;
 
  for (int i = 0; i < 256; i++) {
      if (fileTable[i].inUse && fileTable[i].inodeBlock == inodeNumber) {
          memset(&fileTable[i], 0, sizeof(fileTable[i]));
          filePointer[i] = 0;
      }
  }
 
     return 0;
 }
 
int tfs_rename(fileDescriptor FD, char* newName)
{
    unsigned char existingInodeNumber;
    unsigned char inode[BLOCKSIZE];
    unsigned char nameField[11];
    unsigned char existingInode[BLOCKSIZE];
    int result;

    if (mountedDisk < 0 || FD < 0 || FD >= 256 ||
        !fileTable[FD].inUse || make_name_field(newName, nameField) < 0 ||
        read_inode((unsigned char)fileTable[FD].inodeBlock, inode) < 0)
        return -1;

    result = find_inode(nameField, &existingInodeNumber, existingInode);
    if (result < 0 ||
        (result == 1 &&
         existingInodeNumber != (unsigned char)fileTable[FD].inodeBlock))
        return -1;

    memcpy(&inode[4], nameField, 11);
    if (writeBlock(mountedDisk, fileTable[FD].inodeBlock, inode) < 0)
        return -1;

    for (int i = 0; i < 256; i++) {
        if (fileTable[i].inUse &&
            fileTable[i].inodeBlock == fileTable[FD].inodeBlock)
            memcpy(fileTable[i].name, nameField, 11);
    }
    return 0;
}

int tfs_readdir(void)
{
    unsigned char superblock[BLOCKSIZE];
    unsigned char current;
    unsigned char inode[BLOCKSIZE];
    int visited = 0;

    if (mountedDisk < 0 || load_superblock(superblock) < 0)
        return -1;

    current = superblock[6];
    while (current != 0) {
        if (visited >= mountedBlockCount || read_inode(current, inode) < 0)
            return -1;

        if (printf("%.*s\n", 10, (const char *)&inode[4]) < 0)
            return -1;

        current = inode[2];
        visited++;
    }

    return ferror(stdout) ? -1 : 0;
}

int tfs_readByte(fileDescriptor FD, char *buffer)
{
    unsigned char inode[BLOCKSIZE];
    unsigned char blockNumber;
    int position;
    int blockIndex;
    int dataOffset;

    if (mountedDisk < 0 || FD < 0 || FD >= 256 ||
        !fileTable[FD].inUse || buffer == NULL ||
        read_inode((unsigned char)fileTable[FD].inodeBlock, inode) < 0)
        return -1;

    position = filePointer[FD];
    if (position < 0 || (unsigned int)position >= get_u16(inode, 15))
        return -1;

    blockIndex = position / (BLOCKSIZE - 4);
    dataOffset = position % (BLOCKSIZE - 4);
    blockNumber = inode[17];

    for (int i = 0; i <= blockIndex; i++) {
        unsigned char block[BLOCKSIZE];

        if (blockNumber == 0 || !valid_block_pointer(blockNumber) ||
            readBlock(mountedDisk, blockNumber, block) < 0 ||
            block[0] != 3 || block[1] != MAGIC_NUMBER ||
            !valid_block_pointer(block[2]))
            return -1;

        if (i == blockIndex) {
            *buffer = (char)block[4 + dataOffset];
            filePointer[FD]++;
            return 0;
        }

        blockNumber = block[2];
    }

    return -1;
}

int tfs_seek(fileDescriptor FD, int offset)
{
    if (mountedDisk < 0 || FD < 0 || FD >= 256 ||
        !fileTable[FD].inUse || offset < 0)
        return -1;

    filePointer[FD] = offset;
    return 0;
}

int tfs_unmount(void)
{
    if (mountedDisk < 0 || closeDisk(mountedDisk) < 0)
         return -1;

     mountedDisk = -1;
    mountedBlockCount = 0;
    memset(fileTable, 0, sizeof(fileTable));
    memset(filePointer, 0, sizeof(filePointer));
     return 0;
 }

 
static int load_superblock(unsigned char *superblock)
{
 if (mountedDisk < 0 ||
     readBlock(mountedDisk, 0, superblock) < 0 ||
     superblock[0] != 1 ||
     superblock[1] != MAGIC_NUMBER ||
     get_u16(superblock, 4) !=
         (unsigned int)mountedBlockCount ||
     !valid_block_pointer(superblock[6]) ||
     !valid_block_pointer(superblock[7]))
     return -1;

 return 0;
}

static int read_inode(unsigned char blockNumber, unsigned char *inode)
{
 if (blockNumber == 0 || !valid_block_pointer(blockNumber) ||
     readBlock(mountedDisk, blockNumber, inode) < 0 ||
     inode[0] != 2 ||
     inode[1] != MAGIC_NUMBER ||
     !valid_block_pointer(inode[2]) ||
     !valid_block_pointer(inode[17]))
     return -1;

 return 0;
}

static int count_typed_chain(unsigned char firstBlock, unsigned char type,
                          int *count)
{
 unsigned char current = firstBlock;
 int total = 0;

    while (current != 0) {
        unsigned char block[BLOCKSIZE];

        if (!valid_block_pointer(current) || total >= mountedBlockCount ||
            readBlock(mountedDisk, current, block) < 0 ||
            block[0] != type ||
            block[1] != MAGIC_NUMBER ||
            !valid_block_pointer(block[2]))
            return -1;

        current = block[2];
       total++;
   }

    *count = total;
    return 0;
}


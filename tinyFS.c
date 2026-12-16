#define _POSIX_C_SOURCE 200809L

#include "tinyFS.h"

#include <ctype.h>
#include <stdio.h>
#include <stdint.h>
#include <sys/stat.h>
#include <string.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#define TFS_HEADER_BLOCKS 1
#define TFS_MAX_BLOCK_COUNT 256
#define TFS_HEADER_FORMAT_MARKER 1
#define TFS_HEADER_VERSION 3
#define TFS_PASSWORD_MARKER_OFFSET 8

int mountedDisk = -1;
FileTableEntry fileTable[256] = {0};
int filePointer[256] = {0};
static int mountedBlockCount;
static unsigned char mountedEncryptionKey[32];
static const unsigned char passwordMarker[16] = "TFS-KDF2-KEY-OK!";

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

static int derive_key_from_password_and_header_salt(
    const char *password,
    unsigned char key[32],
    const unsigned char headerSalt[16])
{
    if (password == NULL || password[0] == '\0' ||
        key == NULL || headerSalt == NULL)
        return TFS_ERR_INVALID_ARGUMENT;

    if (PKCS5_PBKDF2_HMAC(password, -1, headerSalt, 16,
                          100000, EVP_sha256(),
                          32, key) != 1)
        return TFS_ERR_IO;

    return 0;
}
static int crypt_fs_block(int encrypt, int blockNumber,
                          const unsigned char input[BLOCKSIZE],
                          unsigned char output[BLOCKSIZE],
                          const unsigned char key[32])
{
    //scratch buffer
    unsigned char result[BLOCKSIZE + EVP_MAX_BLOCK_LENGTH];
    unsigned char tweak[16] = {0};
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    uint64_t sector = (uint64_t)(unsigned int)blockNumber;
    int written = 0;
    int final = 0;
    int ok;

    if (!ctx)
        return TFS_ERR_IO;

    for (size_t i = 0; i < sizeof(sector); i++)
        tweak[i] = (unsigned char)(sector >> (i * 8));

    if (encrypt) {
        ok = EVP_EncryptInit_ex(ctx, EVP_aes_128_xts(), NULL,
                                key, tweak);
        if (ok == 1)
            ok = EVP_EncryptUpdate(ctx, result, &written, input, BLOCKSIZE);
        if (ok == 1)
            ok = EVP_EncryptFinal_ex(ctx, result + written, &final);
    } else {
        ok = EVP_DecryptInit_ex(ctx, EVP_aes_128_xts(), NULL,
                                key, tweak);
        if (ok == 1)
            ok = EVP_DecryptUpdate(ctx, result, &written, input, BLOCKSIZE);
        if (ok == 1)
            ok = EVP_DecryptFinal_ex(ctx, result + written, &final);
    }
    EVP_CIPHER_CTX_free(ctx);

    if (ok != 1 || written + final != BLOCKSIZE)
        return TFS_ERR_IO;

    memcpy(output, result, BLOCKSIZE);
    return 0;
}

static int read_fs_block(int disk, int blockNumber,
                         unsigned char block[BLOCKSIZE],
                         const unsigned char key[32])
{
    unsigned char ciphertext[BLOCKSIZE];

    if (blockNumber < 0 || blockNumber >= TFS_MAX_BLOCK_COUNT ||
        readBlock(disk, blockNumber + TFS_HEADER_BLOCKS, ciphertext) < 0)
        return TFS_ERR_IO;
    return crypt_fs_block(0, blockNumber, ciphertext, block, key);
}

static int write_fs_block(int disk, int blockNumber,
                          const unsigned char block[BLOCKSIZE],
                          const unsigned char key[32])
{
    unsigned char ciphertext[BLOCKSIZE];

    if (blockNumber < 0 || blockNumber >= TFS_MAX_BLOCK_COUNT)
        return TFS_ERR_IO;
    if (crypt_fs_block(1, blockNumber, block, ciphertext, key) < 0)
        return TFS_ERR_IO;
    if (writeBlock(disk, blockNumber + TFS_HEADER_BLOCKS, ciphertext) < 0)
        return TFS_ERR_IO;
    return 0;
}

static int read_fs_header(int disk, unsigned char header[BLOCKSIZE])
{
    if (readBlock(disk, 0, header) < 0)
        return TFS_ERR_IO;
    return 0;
}

static int write_fs_header(int disk, unsigned char header[BLOCKSIZE])
{
    if (writeBlock(disk, 0, header) < 0)
        return TFS_ERR_IO;
    return 0;
}


static int count_free_blocks(int *count)
{
    unsigned char superblock[BLOCKSIZE];
    int status;

    status = load_superblock(superblock);
    if (status < 0)
        return status;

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
    int status;

    status = load_superblock(superblock);
    if (status < 0)
        return status;
    status = count_typed_chain(superblock[6], 2, &count);
    if (status < 0)
        return status;
    status = count_typed_chain(superblock[7], 4, &count);
    if (status < 0)
        return status;

    current = superblock[6];
    while (current != 0) {
        unsigned char inode[BLOCKSIZE];

        if (visited >= mountedBlockCount)
            return TFS_ERR_CORRUPT;
        status = read_inode(current, inode);
        if (status < 0)
            return status;
        status = count_typed_chain(inode[17], 3, &count);
        if (status < 0)
            return status;

        current = inode[2];
        visited++;
    }

    for (int i = 1; i < mountedBlockCount; i++) {
        unsigned char block[BLOCKSIZE];

        if (read_fs_block(mountedDisk, i, block, mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
        if (block[1] != MAGIC_NUMBER ||
            (block[0] != 2 && block[0] != 3 && block[0] != 4) ||
            !valid_block_pointer(block[2]))
            return TFS_ERR_CORRUPT;

        if (block[0] == 2 && !valid_block_pointer(block[17]))
            return TFS_ERR_CORRUPT;
    }

    return 0;
}

static int allocate_block(unsigned char *allocated)
{
  unsigned char superblock[BLOCKSIZE];
  unsigned char block[BLOCKSIZE];
  unsigned char blockNumber;
  int status;

  status = load_superblock(superblock);
  if (status < 0)
      return status;

  blockNumber = superblock[7];
  if (blockNumber == 0)
      return TFS_ERR_NO_SPACE;
  if (!valid_block_pointer(blockNumber))
      return TFS_ERR_CORRUPT;
  if (read_fs_block(mountedDisk, blockNumber, block, mountedEncryptionKey) < 0)
      return TFS_ERR_IO;
  if (block[0] != 4 || block[1] != MAGIC_NUMBER ||
      !valid_block_pointer(block[2]))
      return TFS_ERR_CORRUPT;

  superblock[7] = block[2];
  if (write_fs_block(mountedDisk, 0, superblock, mountedEncryptionKey) < 0)
      return TFS_ERR_IO;

  *allocated = blockNumber;
  return 0;
}

static int make_name_field(const char *name,
                         unsigned char field[11])
{
  size_t length;

  if (name == NULL)
      return TFS_ERR_INVALID_ARGUMENT;

  length = strnlen(name, 11);
  if (length == 0 || length > 10)
      return TFS_ERR_INVALID_NAME;

  memset(field, 0, 11);
  for (size_t i = 0; i < length; i++) {
      if (!isalnum((unsigned char)name[i]))
          return TFS_ERR_INVALID_NAME;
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
  int status;

  status = load_superblock(superblock);
  if (status < 0)
    return status;

  current = superblock[6];
  while (current != 0) {
      if (visited >= mountedBlockCount)
          return TFS_ERR_CORRUPT;
      status = read_inode(current, inode);
      if (status < 0)
          return status;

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
  int status;

  if (blockNumber == 0 || !valid_block_pointer(blockNumber))
      return TFS_ERR_CORRUPT;
  status = load_superblock(superblock);
  if (status < 0)
      return status;
  if (read_fs_block(mountedDisk, blockNumber, block, mountedEncryptionKey) < 0)
      return TFS_ERR_IO;
  if (block[1] != MAGIC_NUMBER || block[0] == 4)
      return TFS_ERR_CORRUPT;

  memset(block, 0, BLOCKSIZE);
  block[0] = 4;
  block[1] = MAGIC_NUMBER;
  block[2] = superblock[7];
  if (write_fs_block(mountedDisk, blockNumber, block, mountedEncryptionKey) < 0)
      return TFS_ERR_IO;

  superblock[7] = blockNumber;
  return write_fs_block(mountedDisk, 0, superblock, mountedEncryptionKey) < 0
      ? TFS_ERR_IO
      : 0;
}

static int free_chain(unsigned char firstBlock, unsigned char type)
{
  unsigned char current = firstBlock;
  int released = 0;

  while (current != 0) {
      unsigned char block[BLOCKSIZE];
      unsigned char next;

      if (!valid_block_pointer(current) || released >= mountedBlockCount)
          return TFS_ERR_CORRUPT;
      if (read_fs_block(mountedDisk, current, block, mountedEncryptionKey) < 0)
          return TFS_ERR_IO;
      if (block[0] != type || block[1] != MAGIC_NUMBER ||
          !valid_block_pointer(block[2]))
          return TFS_ERR_CORRUPT;

      next = block[2];
      int status = release_block(current);
      if (status < 0)
          return status;
      current = next;
      released++;
  }

  return 0;
}

int tfs_mkfs(char *filename, int nBytes, const char *password)
{
    int disk;
    int diskBlockCount;
    int blockCount;
    int status;
    unsigned char header[BLOCKSIZE] = {0};
    unsigned char key[32];

    if (filename == NULL || password == NULL || password[0] == '\0' ||
        nBytes < (TFS_HEADER_BLOCKS + 1) * BLOCKSIZE)
        return TFS_ERR_INVALID_ARGUMENT;

    diskBlockCount = nBytes / BLOCKSIZE;
    blockCount = diskBlockCount - TFS_HEADER_BLOCKS;
    if (blockCount < 1 || blockCount > TFS_MAX_BLOCK_COUNT)
        return TFS_ERR_FILE_TOO_LARGE;

    header[0] = TFS_HEADER_FORMAT_MARKER;
    header[1] = TFS_HEADER_VERSION;
    if (RAND_bytes(&header[2], 16) != 1)
        return TFS_ERR_IO;

    status = derive_key_from_password_and_header_salt(password, key, &header[2]);
    if (status < 0)
        return status;

    disk = openDisk(filename, nBytes);
    if (disk < 0) {
        OPENSSL_cleanse(key, sizeof(key));
        return TFS_ERR_IO;
    }

    if (write_fs_header(disk, header) < 0) {
        closeDisk(disk);
        OPENSSL_cleanse(key, sizeof(key));
        return TFS_ERR_IO;
    }

    for (int i = 0; i < blockCount; i++) {
        unsigned char block[BLOCKSIZE] = {0};

        block[0] = (unsigned char)(i == 0 ? 1 : 4);
        block[1] = MAGIC_NUMBER;

        if (i == 0) {
            put_u16(block, 4, (unsigned int)blockCount);
            block[6] = 0;
            block[7] =
                (unsigned char)(blockCount > 1 ? 1 : 0);
            memcpy(block + TFS_PASSWORD_MARKER_OFFSET,
                   passwordMarker, sizeof(passwordMarker));
        } else {
            block[2] =
                (unsigned char)(i + 1 < blockCount ? i + 1 : 0);
        }

        if (write_fs_block(disk, i, block, key) < 0) {
            closeDisk(disk);
            OPENSSL_cleanse(key, sizeof(key));
            return TFS_ERR_IO;
        }
    }

    status = closeDisk(disk);
    OPENSSL_cleanse(key, sizeof(key));
    return status < 0 ? TFS_ERR_IO : 0;
}

int tfs_mount(char *diskname, const char *password)
{
    int disk;
    int diskBlockCount;
    int blockCount;
    struct stat diskInfo;
    unsigned char header[BLOCKSIZE];
    unsigned char superblock[BLOCKSIZE];
    unsigned char key[32];
    int status;

    if (mountedDisk >= 0)
        return TFS_ERR_ALREADY_MOUNTED;
    if (diskname == NULL || password == NULL || password[0] == '\0')
        return TFS_ERR_INVALID_ARGUMENT;

    disk = openDisk(diskname, 0);
    if (disk < 0)
        return TFS_ERR_IO;

    if (fstat(disk, &diskInfo) < 0) {
        closeDisk(disk);
        return TFS_ERR_IO;
    }
    if (diskInfo.st_size % BLOCKSIZE != 0 ||
        diskInfo.st_size / BLOCKSIZE > TFS_MAX_BLOCK_COUNT + TFS_HEADER_BLOCKS ||
        diskInfo.st_size / BLOCKSIZE < TFS_HEADER_BLOCKS + 1) {
        closeDisk(disk);
        return TFS_ERR_CORRUPT;
    }
    if (read_fs_header(disk, header) < 0) {
        closeDisk(disk);
        return TFS_ERR_IO;
    }
    if (header[0] != TFS_HEADER_FORMAT_MARKER ||
        header[1] != TFS_HEADER_VERSION) {
        closeDisk(disk);
        return TFS_ERR_CORRUPT;
    }
    status = derive_key_from_password_and_header_salt(password, key,
                                                       &header[2]);
    if (status < 0) {
        closeDisk(disk);
        return status;
    }
    if (read_fs_block(disk, 0, superblock, key) < 0) {
        closeDisk(disk);
        OPENSSL_cleanse(key, sizeof(key));
        return TFS_ERR_IO;
    }
    if (superblock[0] != 1 || superblock[1] != MAGIC_NUMBER) {
        closeDisk(disk);
        OPENSSL_cleanse(key, sizeof(key));
        return TFS_ERR_CORRUPT;
    }
    if (memcmp(superblock + TFS_PASSWORD_MARKER_OFFSET,
               passwordMarker, sizeof(passwordMarker)) != 0) {
        closeDisk(disk);
        OPENSSL_cleanse(key, sizeof(key));
        return TFS_ERR_CORRUPT;
    }
    diskBlockCount = (int)(diskInfo.st_size / BLOCKSIZE);
    blockCount = diskBlockCount - TFS_HEADER_BLOCKS;
    if (get_u16(superblock, 4) != (unsigned int)blockCount ||
        superblock[6] >= blockCount || superblock[7] >= blockCount) {
        closeDisk(disk);
        OPENSSL_cleanse(key, sizeof(key));
        return TFS_ERR_CORRUPT;
    }

    memcpy(mountedEncryptionKey, key, sizeof(key));
    OPENSSL_cleanse(key, sizeof(key));
    mountedDisk = disk;
    mountedBlockCount = blockCount;
    status = validate_mounted_image();
    if (status < 0) {
        closeDisk(disk);
        mountedDisk = -1;
        mountedBlockCount = 0;
        OPENSSL_cleanse(mountedEncryptionKey, sizeof(mountedEncryptionKey));
        return status;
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
    int status;

    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    status = make_name_field(name, nameField);
    if (status < 0)
        return status;

    for (int i = 0; i < 256; i++) {
        if (!fileTable[i].inUse) {
            descriptor = i;
            break;
        }
    }
    if (descriptor < 0)
        return TFS_ERR_TOO_MANY_OPEN_FILES;

    result = find_inode(nameField, &inodeNumber, inode);
    if (result < 0)
        return result;

    if (result == 0) {
        unsigned char superblock[BLOCKSIZE];

        status = load_superblock(superblock);
        if (status < 0)
            return status;
        status = allocate_block(&inodeNumber);
        if (status < 0)
            return status;
        status = load_superblock(superblock);
        if (status < 0)
            return status;

        memset(inode, 0, sizeof(inode));
        inode[0] = 2;
        inode[1] = MAGIC_NUMBER;
        inode[2] = superblock[6];
        memcpy(&inode[4], nameField, 11);

        if (write_fs_block(mountedDisk, inodeNumber, inode,
                           mountedEncryptionKey) < 0)
            return TFS_ERR_IO;

        superblock[6] = inodeNumber;
        if (write_fs_block(mountedDisk, 0, superblock,
                           mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
    }

    fileTable[descriptor].inUse = 1;
    fileTable[descriptor].inodeBlock = inodeNumber;
    memcpy(fileTable[descriptor].name, nameField, 11);
    filePointer[descriptor] = 0;
    return descriptor;
}

int tfs_closeFile(fileDescriptor FD)
{
    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (FD < 0 || FD >= 256 || !fileTable[FD].inUse)
        return TFS_ERR_INVALID_FD;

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
  int status;

  if (mountedDisk < 0)
      return TFS_ERR_NOT_MOUNTED;
  if (FD < 0 || FD >= 256 || !fileTable[FD].inUse)
      return TFS_ERR_INVALID_FD;
  if (size < 0 || (size > 0 && buffer == NULL))
      return TFS_ERR_INVALID_ARGUMENT;
  if (size > UINT16_MAX)
      return TFS_ERR_FILE_TOO_LARGE;
  status = read_inode((unsigned char)fileTable[FD].inodeBlock, inode);
  if (status < 0)
      return status;
 
  dataBlockCount = (size + BLOCKSIZE - 5) / (BLOCKSIZE - 4);
  if (dataBlockCount > mountedBlockCount - 2)
      return TFS_ERR_NO_SPACE;
  status = count_typed_chain(inode[17], 3, &oldBlockCount);
  if (status < 0)
      return status;
  status = count_free_blocks(&freeBlockCount);
  if (status < 0)
      return status;
  if (dataBlockCount > freeBlockCount + oldBlockCount)
      return TFS_ERR_NO_SPACE;
 
  status = free_chain(inode[17], 3);
  if (status < 0)
      return status;
 
  inode[17] = 0;
  put_u16(inode, 15, 0);
  if (write_fs_block(mountedDisk, fileTable[FD].inodeBlock, inode,
                     mountedEncryptionKey) < 0)
      return TFS_ERR_IO;

  for (int i = 0; i < dataBlockCount; i++) {
      status = allocate_block(&dataBlocks[i]);
      if (status < 0)
          return status;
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
      if (write_fs_block(mountedDisk, dataBlocks[i], block,
                         mountedEncryptionKey) < 0)
          return TFS_ERR_IO;
  }

  inode[17] = (unsigned char)(dataBlockCount > 0 ? dataBlocks[0] : 0);
  put_u16(inode, 15, (unsigned int)size);
  if (write_fs_block(mountedDisk, fileTable[FD].inodeBlock, inode,
                     mountedEncryptionKey) < 0)
      return TFS_ERR_IO;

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
  int status;

  if (mountedDisk < 0)
      return TFS_ERR_NOT_MOUNTED;
  if (FD < 0 || FD >= 256 || !fileTable[FD].inUse)
      return TFS_ERR_INVALID_FD;
  status = read_inode((unsigned char)fileTable[FD].inodeBlock, inode);
  if (status < 0)
      return status;
  status = load_superblock(superblock);
  if (status < 0)
      return status;

  inodeNumber = (unsigned char)fileTable[FD].inodeBlock;
  current = superblock[6];
  while (current != 0 && current != inodeNumber) {
      unsigned char previousInode[BLOCKSIZE];

      if (visited >= mountedBlockCount)
          return TFS_ERR_CORRUPT;
      status = read_inode(current, previousInode);
      if (status < 0)
          return status;
      previous = current;
      current = previousInode[2];
      visited++;
  }
  if (current == 0)
      return TFS_ERR_CORRUPT;
 
  if (previous == 0) {
      superblock[6] = inode[2];
      if (write_fs_block(mountedDisk, 0, superblock,
                         mountedEncryptionKey) < 0)
          return TFS_ERR_IO;
  } else {
      unsigned char previousInode[BLOCKSIZE];

      status = read_inode(previous, previousInode);
      if (status < 0)
          return status;
      previousInode[2] = inode[2];
      if (write_fs_block(mountedDisk, previous, previousInode,
                         mountedEncryptionKey) < 0)
          return TFS_ERR_IO;
  }

  status = free_chain(inode[17], 3);
  if (status < 0)
      return status;
  status = release_block(inodeNumber);
  if (status < 0)
      return status;
 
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
    int status;

    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (FD < 0 || FD >= 256 || !fileTable[FD].inUse)
        return TFS_ERR_INVALID_FD;
    status = make_name_field(newName, nameField);
    if (status < 0)
        return status;
    status = read_inode((unsigned char)fileTable[FD].inodeBlock, inode);
    if (status < 0)
        return status;

    result = find_inode(nameField, &existingInodeNumber, existingInode);
    if (result < 0)
        return result;
    if (result == 1 &&
        existingInodeNumber != (unsigned char)fileTable[FD].inodeBlock)
        return TFS_ERR_NAME_EXISTS;

    memcpy(&inode[4], nameField, 11);
    if (write_fs_block(mountedDisk, fileTable[FD].inodeBlock, inode,
                       mountedEncryptionKey) < 0)
        return TFS_ERR_IO;

    for (int i = 0; i < 256; i++) {
        if (fileTable[i].inUse &&
            fileTable[i].inodeBlock == fileTable[FD].inodeBlock)
            memcpy(fileTable[i].name, nameField, 11);
    }
    return 0;
}

int tfs_displayFragments(void)
{
    unsigned char superblock[BLOCKSIZE];
    int status;

    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (mountedBlockCount < 1)
        return TFS_ERR_CORRUPT;
    status = load_superblock(superblock);
    if (status < 0)
        return status;

    if (puts("Block map (S=super, I=inode, D=data, F=free; *=allocated):") ==
        EOF)
        return TFS_ERR_IO;
    for (int i = 0; i < mountedBlockCount; i++) {
        unsigned char block[BLOCKSIZE];
        char type;

        if (read_fs_block(mountedDisk, i, block, mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
        if (block[1] != MAGIC_NUMBER)
            return TFS_ERR_CORRUPT;

        switch (block[0]) {
        case 1:
            if (i != 0)
                return TFS_ERR_CORRUPT;
            type = 'S';
            break;
        case 2:
            type = 'I';
            break;
        case 3:
            type = 'D';
            break;
        case 4:
            type = 'F';
            break;
        default:
            return TFS_ERR_CORRUPT;
        }

        if (printf("%d:%c%s ", i, type, type == 'F' ? "" : "*") < 0)
            return TFS_ERR_IO;
        if ((i + 1) % 8 == 0 || i + 1 == mountedBlockCount)
            putchar('\n');
    }

    return ferror(stdout) ? TFS_ERR_IO : 0;
}

int tfs_defrag(void)
{
    unsigned char blocks[256][BLOCKSIZE];
    int blockMap[256] = {0};
    int nextAllocatedBlock = 1;
    int status;

    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (mountedBlockCount < 1 || mountedBlockCount > 256)
        return TFS_ERR_CORRUPT;
    status = validate_mounted_image();
    if (status < 0)
        return status;

    for (int i = 0; i < mountedBlockCount; i++) {
        if (read_fs_block(mountedDisk, i, blocks[i], mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
    }

    if (blocks[0][0] != 1 || blocks[0][1] != MAGIC_NUMBER)
        return TFS_ERR_CORRUPT;

    for (int i = 1; i < mountedBlockCount; i++) {
        if (blocks[i][1] != MAGIC_NUMBER)
            return TFS_ERR_CORRUPT;

        if (blocks[i][0] == 2 || blocks[i][0] == 3) {
            blockMap[i] = nextAllocatedBlock++;
        } else if (blocks[i][0] != 4) {
            return TFS_ERR_CORRUPT;
        }
    }

    for (int i = 1; i < mountedBlockCount; i++) {
        unsigned char type = blocks[i][0];

        if (type == 2 || type == 3) {
            unsigned char *pointers[2];
            int pointerCount = 1;

            pointers[0] = &blocks[i][2];
            if (type == 2) {
                pointers[1] = &blocks[i][17];
                pointerCount = 2;
            }

            for (int j = 0; j < pointerCount; j++) {
                unsigned char oldBlock = *pointers[j];

                if (oldBlock == 0)
                    continue;
                if (oldBlock >= mountedBlockCount || blockMap[oldBlock] == 0)
                    return TFS_ERR_CORRUPT;
                *pointers[j] = (unsigned char)blockMap[oldBlock];
            }
        }
    }

    if (blocks[0][6] != 0) {
        unsigned char root = blocks[0][6];

        if (root >= mountedBlockCount || blockMap[root] == 0)
            return TFS_ERR_CORRUPT;
        blocks[0][6] = (unsigned char)blockMap[root];
    }
    blocks[0][7] = nextAllocatedBlock < mountedBlockCount
        ? (unsigned char)nextAllocatedBlock
        : 0;

    for (int i = 0; i < 256; i++) {
        if (fileTable[i].inUse) {
            int oldBlock = fileTable[i].inodeBlock;

            if (oldBlock <= 0 || oldBlock >= mountedBlockCount ||
                blocks[oldBlock][0] != 2 || blockMap[oldBlock] == 0)
                return TFS_ERR_CORRUPT;
        }
    }

    for (int i = 1; i < mountedBlockCount; i++) {
        if (blockMap[i] != 0 &&
            write_fs_block(mountedDisk, blockMap[i], blocks[i],
                           mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
    }

    for (int i = nextAllocatedBlock; i < mountedBlockCount; i++) {
        unsigned char freeBlock[BLOCKSIZE] = {0};

        freeBlock[0] = 4;
        freeBlock[1] = MAGIC_NUMBER;
        freeBlock[2] =
            (unsigned char)(i + 1 < mountedBlockCount ? i + 1 : 0);
        if (write_fs_block(mountedDisk, i, freeBlock,
                           mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
    }

    if (write_fs_block(mountedDisk, 0, blocks[0], mountedEncryptionKey) < 0)
        return TFS_ERR_IO;

    for (int i = 0; i < 256; i++) {
        if (fileTable[i].inUse)
            fileTable[i].inodeBlock =
                blockMap[fileTable[i].inodeBlock];
    }

    return 0;
}

int tfs_readdir(void)
{
    unsigned char superblock[BLOCKSIZE];
    unsigned char current;
    unsigned char inode[BLOCKSIZE];
    int visited = 0;
    int status;

    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    status = load_superblock(superblock);
    if (status < 0)
        return status;

    current = superblock[6];
    while (current != 0) {
        if (visited >= mountedBlockCount)
            return TFS_ERR_CORRUPT;
        status = read_inode(current, inode);
        if (status < 0)
            return status;

        if (printf("%.*s\n", 10, (const char *)&inode[4]) < 0)
            return TFS_ERR_IO;

        current = inode[2];
        visited++;
    }

    return ferror(stdout) ? TFS_ERR_IO : 0;
}

int tfs_readByte(fileDescriptor FD, char *buffer)
{
    unsigned char inode[BLOCKSIZE];
    unsigned char blockNumber;
    int position;
    int blockIndex;
    int dataOffset;
    int status;

    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (FD < 0 || FD >= 256 || !fileTable[FD].inUse)
        return TFS_ERR_INVALID_FD;
    if (buffer == NULL)
        return TFS_ERR_INVALID_ARGUMENT;
    status = read_inode((unsigned char)fileTable[FD].inodeBlock, inode);
    if (status < 0)
        return status;

    position = filePointer[FD];
    if (position < 0)
        return TFS_ERR_INVALID_OFFSET;
    if ((unsigned int)position >= get_u16(inode, 15))
        return TFS_ERR_END_OF_FILE;

    blockIndex = position / (BLOCKSIZE - 4);
    dataOffset = position % (BLOCKSIZE - 4);
    blockNumber = inode[17];

    for (int i = 0; i <= blockIndex; i++) {
        unsigned char block[BLOCKSIZE];

        if (blockNumber == 0 || !valid_block_pointer(blockNumber))
            return TFS_ERR_CORRUPT;
        if (read_fs_block(mountedDisk, blockNumber, block,
                          mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
        if (block[0] != 3 || block[1] != MAGIC_NUMBER ||
            !valid_block_pointer(block[2]))
            return TFS_ERR_CORRUPT;

        if (i == blockIndex) {
            *buffer = (char)block[4 + dataOffset];
            filePointer[FD]++;
            return 0;
        }

        blockNumber = block[2];
    }

    return TFS_ERR_CORRUPT;
}

int tfs_seek(fileDescriptor FD, int offset)
{
    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (FD < 0 || FD >= 256 || !fileTable[FD].inUse)
        return TFS_ERR_INVALID_FD;
    if (offset < 0)
        return TFS_ERR_INVALID_OFFSET;

    filePointer[FD] = offset;
    return 0;
}

int tfs_unmount(void)
{
    if (mountedDisk < 0)
        return TFS_ERR_NOT_MOUNTED;
    if (closeDisk(mountedDisk) < 0)
        return TFS_ERR_IO;

    OPENSSL_cleanse(mountedEncryptionKey, sizeof(mountedEncryptionKey));
     mountedDisk = -1;
    mountedBlockCount = 0;
    memset(fileTable, 0, sizeof(fileTable));
    memset(filePointer, 0, sizeof(filePointer));
     return 0;
 }

 
static int load_superblock(unsigned char *superblock)
{
 if (mountedDisk < 0)
     return TFS_ERR_NOT_MOUNTED;
 if (read_fs_block(mountedDisk, 0, superblock, mountedEncryptionKey) < 0)
     return TFS_ERR_IO;
 if (superblock[0] != 1 || superblock[1] != MAGIC_NUMBER ||
     get_u16(superblock, 4) != (unsigned int)mountedBlockCount ||
     !valid_block_pointer(superblock[6]) ||
     !valid_block_pointer(superblock[7]))
     return TFS_ERR_CORRUPT;

 return 0;
}

static int read_inode(unsigned char blockNumber, unsigned char *inode)
{
 if (blockNumber == 0 || !valid_block_pointer(blockNumber))
     return TFS_ERR_CORRUPT;
 if (read_fs_block(mountedDisk, blockNumber, inode,
                   mountedEncryptionKey) < 0)
     return TFS_ERR_IO;
 if (inode[0] != 2 || inode[1] != MAGIC_NUMBER ||
     !valid_block_pointer(inode[2]) ||
     !valid_block_pointer(inode[17]))
     return TFS_ERR_CORRUPT;

 return 0;
}

static int count_typed_chain(unsigned char firstBlock, unsigned char type,
                          int *count)
{
 unsigned char current = firstBlock;
 int total = 0;

    while (current != 0) {
        unsigned char block[BLOCKSIZE];

        if (!valid_block_pointer(current) || total >= mountedBlockCount)
            return TFS_ERR_CORRUPT;
        if (read_fs_block(mountedDisk, current, block,
                          mountedEncryptionKey) < 0)
            return TFS_ERR_IO;
        if (block[0] != type || block[1] != MAGIC_NUMBER ||
            !valid_block_pointer(block[2]))
            return TFS_ERR_CORRUPT;

        current = block[2];
       total++;
   }

    *count = total;
    return 0;
}


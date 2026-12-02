#include <iostream>
#include <string>
#include <cstring>
#include <vector>
#include <assert.h>

#include "LocalFileSystem.h"
#include "ufs.h"

using namespace std;

// Returns number of blocks needed to store size bytes
int numBlocksNeeded(int size) {
  int blocks = size / UFS_BLOCK_SIZE;
  if ((size % UFS_BLOCK_SIZE) != 0) blocks++;
  return blocks;
}

// Returns the lowest free inode in the bitmap and modifies the provided bitmap if found
// Returns -ENOTENOUGHSPACE if there are no free inodes
int findFreeInode(super_t *super, unsigned char *inodeBitmap) {
  for (int i = 0; i < super->num_inodes; i++) {
    int idx = i / 8;
    unsigned char bitmapByte = inodeBitmap[idx];
    if (bitmapByte == 255) i = ((idx + 1) * 8) - 1; // go to LSB of next byte if this one is full
    else {
      unsigned char shiftBy = i % 8;
      if (!((bitmapByte >> shiftBy) & 0x01)) {
        bitmapByte |= 1 << shiftBy;
        inodeBitmap[idx] = bitmapByte;
        return i;
      }
    }
  }
  return -ENOTENOUGHSPACE;
}

// Returns the lowest free data block in the bitmap and modifies the provided bitmap if found
// Returns -ENOTENOUGHSPACE if there are no free data blocks
int findFreeDataBlock(super_t *super, unsigned char *dataBitmap) {
  for (int i = 0; i < super->num_data; i++) {
    int idx = i / 8;
    unsigned char bitmapByte = dataBitmap[idx];
    if (bitmapByte == 255) i = ((idx + 1) * 8) - 1; // go to LSB of next byte if this one is full
    else {
      unsigned char shiftBy = i % 8;
      if (!((bitmapByte >> shiftBy) & 0x01)) {
        bitmapByte |= 1 << shiftBy;
        dataBitmap[idx] = bitmapByte;
        return i + super->data_region_addr; // convert bit map position to data block number
      }
    }
  }
  return -ENOTENOUGHSPACE;
}

// Clears the bit associated with the inode in the bitmap
// Does NOT handle freeing data blocks pointed to by the inode
void freeInode(int inodeNum, unsigned char *inodeBitmap) {
  int idx = inodeNum / 8;
  unsigned char shiftBy = inodeNum % 8;
  inodeBitmap[idx] &= ~(1 << shiftBy);
}

// Clears the bit associated with the data block in the bitmap
void freeDataBlock(super_t *super, int dataBlockNum, unsigned char *dataBitmap) {
  if (dataBlockNum < super->data_region_addr) return; // bitmap only corresponds to blocks in the data region

  int bitPos = dataBlockNum - super->data_region_addr;
  int idx = bitPos / 8;
  unsigned char shiftBy = bitPos % 8;
  dataBitmap[idx] &= ~(1 << shiftBy);
}

LocalFileSystem::LocalFileSystem(Disk *disk) {
  this->disk = disk;
}

void LocalFileSystem::readSuperBlock(super_t *super) {
  int superBlock[UFS_BLOCK_SIZE / sizeof(int)];
  disk->readBlock(0, superBlock);

  super->inode_bitmap_addr = superBlock[0];
  super->inode_bitmap_len = superBlock[1];
  super->data_bitmap_addr = superBlock[2];
  super->data_bitmap_len = superBlock[3];
  super->inode_region_addr = superBlock[4];
  super->inode_region_len = superBlock[5];
  super->data_region_addr = superBlock[6];
  super->data_region_len = superBlock[7];
  super->num_inodes = superBlock[8];
  super->num_data = superBlock[9];
}

void LocalFileSystem::readInodeBitmap(super_t *super, unsigned char *inodeBitmap) {
  for (int i = 0; i < super->inode_bitmap_len; i++) {
    disk->readBlock(super->inode_bitmap_addr + i, inodeBitmap + (UFS_BLOCK_SIZE * i));
  }
}

void LocalFileSystem::writeInodeBitmap(super_t *super, unsigned char *inodeBitmap) {
  for (int i = 0; i < super->inode_bitmap_len; i++) {
    disk->writeBlock(super->inode_bitmap_addr + i, inodeBitmap + (UFS_BLOCK_SIZE * i));
  }
}

void LocalFileSystem::readDataBitmap(super_t *super, unsigned char *dataBitmap) {
  for (int i = 0; i < super->data_bitmap_len; i++) {
    disk->readBlock(super->data_bitmap_addr + i, dataBitmap + (UFS_BLOCK_SIZE * i));
  }
}

void LocalFileSystem::writeDataBitmap(super_t *super, unsigned char *dataBitmap) {
  for (int i = 0; i < super->data_bitmap_len; i++) {
    disk->writeBlock(super->data_bitmap_addr + i, dataBitmap + (UFS_BLOCK_SIZE * i));
  }
}

void LocalFileSystem::readInodeRegion(super_t *super, inode_t *inodes) {
  for (int i = 0; i < super->inode_region_len; i++) {
    disk->readBlock(super->inode_region_addr + i, inodes + ((UFS_BLOCK_SIZE / sizeof(inode_t)) * i));
  }
}

void LocalFileSystem::writeInodeRegion(super_t *super, inode_t *inodes) {
  for (int i = 0; i < super->inode_region_len; i++) {
    disk->writeBlock(super->inode_region_addr + i, inodes + ((UFS_BLOCK_SIZE / sizeof(inode_t)) * i));
  }
}

int LocalFileSystem::lookup(int parentInodeNumber, string name) {
  inode_t parentInode;
  if (stat(parentInodeNumber, &parentInode) != 0) return -EINVALIDINODE;
  if (parentInode.type != UFS_DIRECTORY) return -EINVALIDINODE;

  int num_entries = parentInode.size / sizeof(dir_ent_t);
  int num_entries_searched = 0;
  for (int i = 0; i < numBlocksNeeded(parentInode.size); i++) {
    int dataBlockNum = parentInode.direct[i];
    dir_ent_t dir_entries[UFS_BLOCK_SIZE / sizeof(dir_ent_t)];
    disk->readBlock(dataBlockNum, dir_entries);

    for (dir_ent_t dir_entry : dir_entries) {
      if (num_entries_searched == num_entries) return -ENOTFOUND; // prevent us from interpreting garbage as a dir entry
      if (dir_entry.name == name) return dir_entry.inum;
      num_entries_searched++;
    }
  }
  return -ENOTFOUND;
}

int LocalFileSystem::stat(int inodeNumber, inode_t *inode) {
  if (inodeNumber < 0) return -EINVALIDINODE;

  super_t super;
  readSuperBlock(&super);
  if (inodeNumber > super.num_inodes - 1) return -EINVALIDINODE;

  inode_t inodes[super.inode_region_len * UFS_BLOCK_SIZE / sizeof(inode_t)];
  readInodeRegion(&super, inodes);
  *inode = inodes[inodeNumber];
  return 0;
}

int LocalFileSystem::read(int inodeNumber, void *buffer, int size) {
  if (size < 0) return -EINVALIDSIZE;

  inode_t inode;
  if (stat(inodeNumber, &inode) != 0) return -EINVALIDINODE;

  int bytesRead = 0;
  int directIdx = 0;
  char tmp_buffer[numBlocksNeeded(size) * UFS_BLOCK_SIZE];
  while (size > 0) {
    disk->readBlock(inode.direct[directIdx], tmp_buffer + (UFS_BLOCK_SIZE * directIdx));
    bytesRead += size > UFS_BLOCK_SIZE ? UFS_BLOCK_SIZE : size;
    if (bytesRead >= inode.size) {
      bytesRead = inode.size;
      break;
    }

    size -= UFS_BLOCK_SIZE;
    directIdx++;
  }
  memcpy(buffer, tmp_buffer, bytesRead);
  return bytesRead;
}

int LocalFileSystem::create(int parentInodeNumber, int type, string name) {
  if (name.size() > DIR_ENT_NAME_SIZE) return -EINVALIDNAME;

  inode_t parentInode;
  if (stat(parentInodeNumber, &parentInode) != 0) return -EINVALIDINODE;
  if (parentInode.type != UFS_DIRECTORY) return -EINVALIDINODE;

  int sameNameInodeNum = lookup(parentInodeNumber, name);
  if (sameNameInodeNum > 0) {
    inode_t inode;
    stat(sameNameInodeNum, &inode);

    return inode.type == type ? sameNameInodeNum : -EINVALIDTYPE;
  }

  super_t super;
  readSuperBlock(&super);

  unsigned char inodeBitmap[UFS_BLOCK_SIZE * super.inode_bitmap_len];
  readInodeBitmap(&super, inodeBitmap);
  int inodeNum = findFreeInode(&super, inodeBitmap);
  if (inodeNum < 0) return -ENOTENOUGHSPACE;

  unsigned char dataBitmap[UFS_BLOCK_SIZE * super.data_bitmap_len];
  readDataBitmap(&super, dataBitmap);
  int dataBlockNum;
  if (type == UFS_DIRECTORY) {
    dataBlockNum = findFreeDataBlock(&super, dataBitmap);
    if (dataBlockNum < 0) return -ENOTENOUGHSPACE;
  }

  int num_entries = parentInode.size / sizeof(dir_ent_t);
  int parentNumBlocksAllocated = numBlocksNeeded(parentInode.size);
  dir_ent_t dir_entries[parentNumBlocksAllocated * UFS_BLOCK_SIZE / sizeof(dir_ent_t)];
  read(parentInodeNumber, dir_entries, parentInode.size);
  if (parentInode.size < (parentNumBlocksAllocated * UFS_BLOCK_SIZE)) {
    dir_ent_t new_dir_entry = dir_entries[num_entries];
    new_dir_entry.inum = inodeNum;
    memset(new_dir_entry.name, 0, DIR_ENT_NAME_SIZE); // remove garbage
    memcpy(new_dir_entry.name, name.c_str(), name.size());
    dir_entries[num_entries] = new_dir_entry;
    parentInode.size += sizeof(dir_ent_t);

    inode_t inodes[super.inode_region_len * UFS_BLOCK_SIZE / sizeof(inode_t)];
    readInodeRegion(&super, inodes);
    inodes[parentInodeNumber] = parentInode;
    writeInodeRegion(&super, inodes);

    int lastBlockIdx = parentNumBlocksAllocated - 1;
    disk->writeBlock(parentInode.direct[lastBlockIdx], dir_entries + ((UFS_BLOCK_SIZE / sizeof(dir_ent_t)) * lastBlockIdx));

    writeInodeBitmap(&super, inodeBitmap);
    writeDataBitmap(&super, dataBitmap);
  }
  else {
    if (parentNumBlocksAllocated == DIRECT_PTRS) return -ENOTENOUGHSPACE;

    int parentNewDataBlockNum = findFreeDataBlock(&super, dataBitmap);
    if (parentNewDataBlockNum < 0) return -ENOTENOUGHSPACE;

    dir_ent_t new_dir_entry_block[UFS_BLOCK_SIZE / sizeof(dir_ent_t)];
    dir_ent_t new_dir_entry = new_dir_entry_block[0];
    new_dir_entry.inum = inodeNum;
    memset(new_dir_entry.name, 0, DIR_ENT_NAME_SIZE); // remove garbage
    memcpy(new_dir_entry.name, name.c_str(), name.size());
    new_dir_entry_block[0] = new_dir_entry;
    parentInode.size += sizeof(dir_ent_t);
    parentInode.direct[parentNumBlocksAllocated] = parentNewDataBlockNum;

    writeInodeBitmap(&super, inodeBitmap);
    writeDataBitmap(&super, dataBitmap);

    inode_t inodes[super.inode_region_len * UFS_BLOCK_SIZE / sizeof(inode_t)];
    readInodeRegion(&super, inodes);
    inodes[parentInodeNumber] = parentInode;
    writeInodeRegion(&super, inodes);

    int lastBlockIdx = parentNumBlocksAllocated;
    disk->writeBlock(parentInode.direct[lastBlockIdx], new_dir_entry_block);
  }

  inode_t inodes[super.inode_region_len * UFS_BLOCK_SIZE / sizeof(inode_t)];
  readInodeRegion(&super, inodes);
  inode_t newInode = inodes[inodeNum];
  newInode.type = type;
  newInode.size = type == UFS_REGULAR_FILE ? 0 : (2 * sizeof(dir_ent_t));
  if (type == UFS_DIRECTORY) newInode.direct[0] = dataBlockNum;
  inodes[inodeNum] = newInode;
  writeInodeRegion(&super, inodes);

  if (type == UFS_DIRECTORY) {
    dir_ent_t new_dir_entries[UFS_BLOCK_SIZE / sizeof(dir_ent_t)];

    dir_ent_t this_dir_entry = new_dir_entries[0];
    this_dir_entry.inum = inodeNum;
    memset(this_dir_entry.name, 0, DIR_ENT_NAME_SIZE); // remove garbage
    this_dir_entry.name[0] = '.';
    new_dir_entries[0] = this_dir_entry;

    dir_ent_t parent_dir_entry = new_dir_entries[1];
    parent_dir_entry.inum = parentInodeNumber;
    memset(parent_dir_entry.name, 0, DIR_ENT_NAME_SIZE); // remove garbage
    parent_dir_entry.name[0] = '.';
    parent_dir_entry.name[1] = '.';
    new_dir_entries[1] = parent_dir_entry;

    disk->writeBlock(dataBlockNum, new_dir_entries);
  }

  return inodeNum;
}

int LocalFileSystem::write(int inodeNumber, const void *buffer, int size) {
  if (size < 0) return -EINVALIDSIZE;

  inode_t inode;
  if (stat(inodeNumber, &inode) != 0) return -EINVALIDINODE;
  if (inode.type != UFS_REGULAR_FILE) return -EINVALIDTYPE;

  int numBlocksAllocated = numBlocksNeeded(inode.size);
  int requiredBlocks = numBlocksNeeded(size);

  super_t super;
  readSuperBlock(&super);

  if (requiredBlocks < numBlocksAllocated) {
    unsigned char dataBitmap[UFS_BLOCK_SIZE * super.data_bitmap_len];
    readDataBitmap(&super, dataBitmap);
    
    while (numBlocksAllocated > requiredBlocks) {
      numBlocksAllocated--;
      freeDataBlock(&super, inode.direct[numBlocksAllocated], dataBitmap);
    }
    writeDataBitmap(&super, dataBitmap);
  }
  else if (requiredBlocks > numBlocksAllocated) {
    unsigned char dataBitmap[UFS_BLOCK_SIZE * super.data_bitmap_len];
    readDataBitmap(&super, dataBitmap);
    bool bitmapModified = false;

    while (numBlocksAllocated < requiredBlocks) {
      if (numBlocksAllocated == DIRECT_PTRS) {
        size = MAX_FILE_SIZE;
        break;
      }

      int dataBlockNum = findFreeDataBlock(&super, dataBitmap);
      if (dataBlockNum < 0) {
        size = numBlocksAllocated * UFS_BLOCK_SIZE;
        break;
      }
      bitmapModified = true;
      inode.direct[numBlocksAllocated] = dataBlockNum;
      numBlocksAllocated++;
    }
    if (bitmapModified) writeDataBitmap(&super, dataBitmap);
  }

  inode.size = size;
  inode_t inodes[UFS_BLOCK_SIZE * super.inode_region_len / sizeof(inode_t)];
  readInodeRegion(&super, inodes);
  inodes[inodeNumber] = inode;
  writeInodeRegion(&super, inodes);

  char tmp_buffer[numBlocksNeeded(size) * UFS_BLOCK_SIZE];
  memcpy(tmp_buffer, buffer, size);
  for (int i = 0; i < numBlocksAllocated; i++) {
    disk->writeBlock(inode.direct[i], tmp_buffer + (UFS_BLOCK_SIZE * i));
  }
  return size;
}

int LocalFileSystem::unlink(int parentInodeNumber, string name) {
  if (name.size() > DIR_ENT_NAME_SIZE) return -EINVALIDNAME;
  if ((name == ".") || (name == "..")) return -EUNLINKNOTALLOWED;

  inode_t parentInode;
  if (stat(parentInodeNumber, &parentInode) != 0) return -EINVALIDINODE;
  if (parentInode.type != UFS_DIRECTORY) return -EINVALIDINODE;

  int numBlocksAllocated = numBlocksNeeded(parentInode.size);
  dir_ent_t dir_entries[numBlocksAllocated * UFS_BLOCK_SIZE / sizeof(dir_ent_t)];
  read(parentInodeNumber, dir_entries, parentInode.size);

  int num_entries = parentInode.size / sizeof(dir_ent_t);
  bool copy = false;
  for (int i = 0; i < num_entries; i++) {
    if (dir_entries[i].name == name) {
      inode_t inode;
      stat(dir_entries[i].inum, &inode);
      if ((inode.type == UFS_DIRECTORY) && ((unsigned long)(inode.size) > (2 * sizeof(dir_ent_t)))) return -EDIRNOTEMPTY;
      copy = true;

      super_t super;
      readSuperBlock(&super);

      unsigned char inodeBitmap[UFS_BLOCK_SIZE * super.inode_bitmap_len];
      readInodeBitmap(&super, inodeBitmap);

      unsigned char dataBitmap[UFS_BLOCK_SIZE * super.data_bitmap_len];
      readDataBitmap(&super, dataBitmap);

      for (int j = 0; j < numBlocksNeeded(inode.size); j++) {
        freeDataBlock(&super, inode.direct[j], dataBitmap);
      }
      freeInode(dir_entries[i].inum, inodeBitmap);

      parentInode.size -= sizeof(dir_ent_t);
      if (numBlocksNeeded(parentInode.size) < numBlocksAllocated) {
        numBlocksAllocated--;
        freeDataBlock(&super, parentInode.direct[numBlocksAllocated], dataBitmap);
      }

      writeInodeBitmap(&super, inodeBitmap);
      writeDataBitmap(&super, dataBitmap);

      inode_t inodes[UFS_BLOCK_SIZE * super.inode_region_len / sizeof(inode_t)];
      readInodeRegion(&super, inodes);
      inodes[parentInodeNumber] = parentInode;
      writeInodeRegion(&super, inodes);
    }
    if (copy && (i < (num_entries - 1))) dir_entries[i] = dir_entries[i + 1];
  }

  if (copy) {
    for (int i = 0; i < numBlocksAllocated; i++) {
      disk->writeBlock(parentInode.direct[i], dir_entries + ((UFS_BLOCK_SIZE / sizeof(dir_ent_t)) * i));
    }
  }

  return 0;
}


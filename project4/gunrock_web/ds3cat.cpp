#include <iostream>
#include <string>
#include <algorithm>
#include <cstring>

#include "LocalFileSystem.h"
#include "Disk.h"
#include "ufs.h"

using namespace std;

// Returns number of blocks needed to store size bytes
int numBlocksRequired(int size) {
  if (size == 0) return 1;

  int blocks = size / UFS_BLOCK_SIZE;
  if ((size % UFS_BLOCK_SIZE) != 0) blocks++;
  return blocks;
}

int main(int argc, char *argv[]) {
  if (argc != 3) {
    cerr << argv[0] << ": diskImageFile inodeNumber" << endl;
    return 1;
  }
  string errorMessage = "Error reading file";

  // Parse command line arguments
  Disk *disk = new Disk(argv[1], UFS_BLOCK_SIZE);
  LocalFileSystem *fileSystem = new LocalFileSystem(disk);
  int inodeNumber = stoi(argv[2]);

  inode_t inode;
  if (fileSystem->stat(inodeNumber, &inode) < 0) {
    cerr << errorMessage << endl;
    delete disk;
    delete fileSystem;
    return 1;
  }
  if (inode.type == UFS_DIRECTORY) {
    cerr << errorMessage << endl;
    delete disk;
    delete fileSystem;
    return 1;
  }

  cout << "File blocks" << endl;
  for (int i = 0; i < numBlocksRequired(inode.size); i++) {
    cout << inode.direct[i] << endl;
  }
  cout << endl;

  char data[inode.size + 1]; // add extra byte for terminating character
  if (fileSystem->read(inodeNumber, data, inode.size) < 0) {
    cerr << errorMessage << endl;
    delete disk;
    delete fileSystem;
    return 1;
  }
  data[inode.size] = '\0';
  cout << "File data" << endl;
  cout << data;

  delete disk;
  delete fileSystem;

  return 0;
}

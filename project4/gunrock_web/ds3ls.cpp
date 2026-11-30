#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <cstring>

#include "StringUtils.h"
#include "LocalFileSystem.h"
#include "Disk.h"
#include "ufs.h"

using namespace std;

// Use this function with std::sort for directory entries
bool compareByName(const dir_ent_t& a, const dir_ent_t& b) {
    return std::strcmp(a.name, b.name) < 0;
}

int main(int argc, char *argv[]) {
  if (argc != 3) {
    cerr << argv[0] << ": diskImageFile directory" << endl;
    cerr << "For example:" << endl;
    cerr << "    $ " << argv[0] << " tests/disk_images/a.img /a/b" << endl;
    return 1;
  }
  string errorMessage = "Directory not found";

  // parse command line arguments
  Disk *disk = new Disk(argv[1], UFS_BLOCK_SIZE);
  LocalFileSystem *fileSystem = new LocalFileSystem(disk);
  string directory = string(argv[2]);
  stringstream dirStream(directory);

  int inodeNum = 0; // start at root directory inode
  string individualDir;
  string lastDir;
  while (getline(dirStream, individualDir, '/')) {
    if (individualDir == "") continue;
    lastDir = individualDir;
    inodeNum = fileSystem->lookup(inodeNum, individualDir);
    if (inodeNum < 0) {
      cerr << errorMessage << endl;
      delete disk;
      delete fileSystem;
      return 1;
    }
  }

  inode_t inode;
  if (fileSystem->stat(inodeNum, &inode) < 0) {
    cerr << errorMessage << endl;
    delete disk;
    delete fileSystem;
    return 1;
  }

  switch (inode.type) {
    case UFS_REGULAR_FILE:
      cout << inodeNum << "\t" << lastDir << endl;
      break;

    case UFS_DIRECTORY:
    {
      dir_ent_t dir_entries[inode.size / sizeof(dir_ent_t)];
      if (fileSystem->read(inodeNum, dir_entries, inode.size) < 0) {
        cerr << errorMessage << endl;
        delete disk;
        delete fileSystem;
        return 1;
      }

      vector<dir_ent_t> dir_entry_vec(dir_entries, dir_entries + (inode.size / sizeof(dir_ent_t)));
      std::sort(dir_entry_vec.begin(), dir_entry_vec.end(), compareByName);
      for (dir_ent_t dir_entry : dir_entry_vec) {
        cout << dir_entry.inum << "\t" << dir_entry.name << endl;
      }
      break;
    }
    
    default:
      cerr << errorMessage << endl;
      delete disk;
      delete fileSystem;
      return 1;
  }

  delete disk;
  delete fileSystem;
  
  return 0;
}

#include <iostream>
#include <string>

#include <fcntl.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>

#include "LocalFileSystem.h"
#include "Disk.h"
#include "ufs.h"

using namespace std;

int main(int argc, char *argv[]) {
  if (argc != 4) {
    cerr << argv[0] << ": diskImageFile src_file dst_inode" << endl;
    cerr << "For example:" << endl;
    cerr << "    $ " << argv[0] << " tests/disk_images/a.img dthread.cpp 3" << endl;
    return 1;
  }

  // Parse command line arguments
  Disk *disk = new Disk(argv[1], UFS_BLOCK_SIZE);
  LocalFileSystem *fileSystem = new LocalFileSystem(disk);
  string srcFile = string(argv[2]);
  int dstInode = stoi(argv[3]);

  int fd = open(srcFile.c_str(), O_RDONLY);
  if (fd == -1) {
    cerr << "Could not open src_file" << endl;
    delete disk;
    delete fileSystem;
    return 1;
  }

  char buf[UFS_BLOCK_SIZE];
  string file_str = "";
  ssize_t status;
  do {
    status = read(fd, buf, UFS_BLOCK_SIZE);
    if (status > 0) file_str.append(buf, status);
    else if (status == -1) {
      cerr << "Could not read from src_file" << endl;
      delete disk;
      delete fileSystem;
      return 1;
    }
  } while (status > 0);

  int bytesToWrite = file_str.size();
  if (bytesToWrite != fileSystem->write(dstInode, file_str.c_str(), bytesToWrite)) {
    cerr << "Could not write to dst_file" << endl;
    delete disk;
    delete fileSystem;
    return 1;
  }

  delete disk;
  delete fileSystem;
  
  return 0;
}

// File: ext2_fs.h
#ifndef EXT2_FS_H
#define EXT2_FS_H

#include "ext2_constants.h"
#include "ext2_structs.h"
#include "ext2_directory.h"
#include "../../ext2_inode.h"

/* Core filesystem routines */
bool    is_empty_storage(void);
void    create_ext2(void);
void    initialize_filesystem_ext2(void);

/* File operations */
int8_t  read(struct EXT2DriverRequest request);
int8_t  write(struct EXT2DriverRequest *request);
int8_t  remove(struct EXT2DriverRequest request); // ii aku ganti nama dari delete, biar gk tabrakan sama fungsi di lib c

#endif // EXT2_FS_H
// File: ext2_directory.h
#ifndef EXT2_DIRECTORY_H
#define EXT2_DIRECTORY_H

#include "ext2_structs.h"
#include "ext2_inode.h"
#include <stdint.h>
#include <stddef.h>

/* Directory entry helpers */
char*  get_entry_name(void *entry);
struct EXT2DirectoryEntry* get_directory_entry(void *ptr, uint32_t offset);
struct EXT2DirectoryEntry* get_next_directory_entry(struct EXT2DirectoryEntry *entry);
uint16_t get_entry_record_len(uint8_t name_len);
uint32_t get_dir_first_child_offset(void *ptr);

/* Directory operations */
void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode);
bool is_directory_empty(uint32_t inode);
int8_t read_directory(struct EXT2DriverRequest *prequest);
int8_t write_directory(struct EXT2DriverRequest *prequest);
bool find_file_inode(uint32_t parent_inode, const char *name, uint32_t name_len);

#endif // EXT2_DIRECTORY_H
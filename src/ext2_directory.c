#include "header/filesystem/ext2_directory.h"

// Add prototype for get_inode if not already included

struct EXT2Inode get_inode(uint32_t inode) {
    struct EXT2Inode result = {0};

    if (inode == 0 || inode > _superblock.s_inodes_count) {
        return result; // inode invalid, kembalikan inode kosong
    }

    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t inode_size = sizeof(struct EXT2Inode);
    uint32_t per_block = BLOCK_SIZE / inode_size;
    uint32_t blk_idx = local / per_block;
    uint32_t offset = local % per_block;

    uint8_t buf[BLOCK_SIZE];
    read_blocks(buf, bgdt.table[bg].bg_inode_table + blk_idx, 1);

    memcpy(&result, buf + offset * inode_size, inode_size);
    return result;
}

/* Directory entry helpers */
char *get_entry_name(void *entry) {
    if (entry == NULL) {
        return NULL; // Return NULL if the entry pointer is invalid
    }
    return (char *)entry + sizeof(struct EXT2DirectoryEntry);
}
struct EXT2DirectoryEntry* get_directory_entry(void *ptr, uint32_t offset) {
    return (struct EXT2DirectoryEntry *)((uint8_t *)ptr + offset);
}
struct EXT2DirectoryEntry* get_next_directory_entry(struct EXT2DirectoryEntry *entry) {
    return (struct EXT2DirectoryEntry *)((uint8_t *)entry + entry->rec_len);
}
uint16_t get_entry_record_len(uint8_t name_len) {
    // Round up to the nearest 4 bytes
    uint16_t record_len = sizeof(struct EXT2DirectoryEntry) + name_len;
    if (record_len % 4 != 0) {
        record_len += 4 - (record_len % 4);
    }
    return record_len;
    // return sizeof(struct EXT2DirectoryEntry) + name_len;
}
uint32_t get_dir_first_child_offset(void *ptr) {
    struct EXT2DirectoryEntry *entry = get_directory_entry(ptr, 0);
    if (!entry) return 0;
    return (uint32_t)((uint8_t *)entry + get_entry_record_len(entry->name_len));
}

/* Directory operations */
void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode) {
    // initialize root directory
    struct BlockBuffer dir_block_buf = {0};
    struct EXT2DirectoryEntry* entry = (struct EXT2DirectoryEntry*)dir_block_buf.buf;
    
    // Entry 1: "."
    entry->inode = inode;
    entry->name_len = 1;
    entry->file_type = EXT2_FT_DIR;
    entry->rec_len = 12;  // 8-byte aligned: 9 (struct) + 1 (name) => round up to 12
    memcpy((char*)(entry + 1), ".", 1); // name starts immediately after the struct

    // Entry 2: ".."
    struct EXT2DirectoryEntry* entry2 = (struct EXT2DirectoryEntry*)((uint8_t*)entry + entry->rec_len);
    entry2->inode = parent_inode;
    entry2->name_len = 2;
    entry2->file_type = EXT2_FT_DIR;
    entry2->rec_len = BLOCK_SIZE - entry->rec_len; // Fill the rest
    memcpy((char*)(entry2 + 1), "..", 2);

    // Write block
    write_blocks(&dir_block_buf, node->i_block[0], 1);
}
bool is_directory_empty(uint32_t inode) {
    struct EXT2Inode node = get_inode(inode);
    if (node.i_size == 0) return true;
    struct BlockBuffer buf;
    read_blocks(&buf, node.i_block[0], 1);
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf.buf;
    if (entry->inode == 0) return true;
    return false;
}
int8_t read_directory(struct EXT2DriverRequest *prequest) {
    // Baca inode folder
    struct EXT2Inode dir_inode = get_inode(prequest->parent_inode);
    struct BlockBuffer buf;
    read_blocks(&buf, dir_inode.i_block[0], 1);

    // Iterasi semua entry, salin ke prequest->buf jika masih muat
    uint32_t offset = 0;
    uint8_t *dst = (uint8_t *)prequest->buf;
    while (offset < dir_inode.i_size) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(buf.buf, offset);
        if (entry->inode != 0) {
            uint16_t rec_len = get_entry_record_len(entry->name_len);
            if (rec_len > prequest->buffer_size) break;
            memcpy(dst, entry, rec_len);
            dst += rec_len;
            prequest->buffer_size -= rec_len;
        }
        offset += entry->rec_len;
    }

    // Update buffer size
    prequest->buffer_size = (uint32_t)(dst - (uint8_t *)prequest->buf);
    return 0;
}
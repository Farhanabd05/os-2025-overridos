#include "header/filesystem/ext2.h"
#include "header/driver/disk.h"
#include <string.h>

const uint8_t fs_signature[BLOCK_SIZE] = {
    'C', 'o', 'u', 'r', 's', 'e', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',  ' ',
    'D', 'e', 's', 'i', 'g', 'n', 'e', 'd', ' ', 'b', 'y', ' ', ' ', ' ', ' ',  ' ',
    'L', 'a', 'b', ' ', 'S', 'i', 's', 't', 'e', 'r', ' ', 'I', 'T', 'B', ' ',  ' ',
    'M', 'a', 'd', 'e', ' ', 'w', 'i', 't', 'h', ' ', '<', '3', ' ', ' ', ' ',  ' ',
    '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '2', '0', '2', '5', '\n',
    [BLOCK_SIZE-2] = 'O',
    [BLOCK_SIZE-1] = 'k',
};

static struct EXT2Superblock superBlock;
static struct EXT2BlockGroupDescriptorTable bgdtCache;

char *get_entry_name(void *entry) {
    return (char *)entry + sizeof(struct EXT2DirectoryEntry);
}

struct EXT2DirectoryEntry *get_directory_entry(void *ptr, uint32_t offset) {
    return (struct EXT2DirectoryEntry *)((uint8_t *)ptr + offset);
}

struct EXT2DirectoryEntry *get_next_directory_entry(struct EXT2DirectoryEntry *entry) {
    if (!entry) return NULL;
    return (struct EXT2DirectoryEntry *)((uint8_t *)entry + entry->rec_len);
}

uint16_t get_entry_record_len(uint8_t name_len) {
    uint16_t size = sizeof(struct EXT2DirectoryEntry) + name_len;
    uint16_t rec_len = (size + 3) & ~3;
    if (rec_len == 0) {
        rec_len = BLOCK_SIZE;
    }
    return rec_len;
}

uint32_t get_dir_first_child_offset(void *ptr) {
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)ptr;
    if (!entry) return 0;
    uint32_t offset = entry->rec_len;
    entry = get_next_directory_entry(entry);
    if (!entry) return offset;
    offset += entry->rec_len;
    return offset;
}

uint32_t inode_to_bgd(uint32_t inode) {
    if (inode == 0) return 0;
    return (inode - 1) / INODES_PER_GROUP;
}

uint32_t inode_to_local(uint32_t inode) {
    if (inode == 0) return 0;
    return (inode - 1) % INODES_PER_GROUP;
}

static void sync_metadata() {
    struct BlockBuffer buf;
    memcpy(buf.buf, &superBlock, sizeof(superBlock));
    write_blocks(&buf, 1, 1);
    memcpy(buf.buf, &bgdtCache, sizeof(bgdtCache));
    write_blocks(&buf, 2, 1);
}

void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode) {
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t dir_block = 0;
    bool found = false;
    
    if (bgdtCache.table[0].bg_block_bitmap != 0) {
        for (uint32_t bg = bgd; bg < GROUPS_COUNT && !found; bg++) {
            if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                struct BlockBuffer bmp;
                read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                    if (bmp.buf[byte] != 0xFF) {
                        for (uint8_t bit = 0; bit < 8; bit++) {
                            uint32_t bit_idx = byte * 8 + bit;
                            if (bit_idx >= BLOCKS_PER_GROUP) break;
                            if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                bmp.buf[byte] |= (1 << bit);
                                write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                bgdtCache.table[bg].bg_free_blocks_count--;
                                superBlock.s_free_blocks_count--;
                                dir_block = bg * BLOCKS_PER_GROUP + bit_idx;
                                found = true;
                                break;
                            }
                        }
                    }
                    if (found) break;
                }
            }
        }
    }
    
    if (!found) {
        uint32_t base_data;
        if (bgd == 0) {
            base_data = 5;
        } else {
            base_data = bgd * BLOCKS_PER_GROUP + 2;
        }
        dir_block = base_data + INODES_TABLE_BLOCK_COUNT;
    }
    
    node->i_mode = EXT2_S_IFDIR;
    node->i_size = BLOCK_SIZE;
    node->i_blocks = 1;
    node->i_block[0] = dir_block;

    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf.buf;
    entry->inode = inode;
    entry->name_len = 1;
    entry->file_type = EXT2_FT_DIR;
    entry->rec_len = get_entry_record_len(1);
    char *name = get_entry_name(entry);
    name[0] = '.';
    
    struct EXT2DirectoryEntry *entry2 = (struct EXT2DirectoryEntry *)((uint8_t *)buf.buf + entry->rec_len);
    entry2->inode = parent_inode;
    entry2->name_len = 2;
    entry2->file_type = EXT2_FT_DIR;
    entry2->rec_len = BLOCK_SIZE - entry->rec_len;
    char *name2 = get_entry_name(entry2);
    name2[0] = '.';
    name2[1] = '.';
    
    write_blocks(&buf, dir_block, 1);
    
    if (bgdtCache.table[0].bg_block_bitmap != 0) {
        sync_metadata();
    }
}

bool is_empty_storage(void) {
    struct BlockBuffer buf;
    read_blocks(&buf, BOOT_SECTOR, 1);
    uint16_t sig = *(uint16_t *)buf.buf;
    // Cek sig sama dengan fs_signature atau tidak
    if (sig == *(uint16_t *)fs_signature) {
        return false;
    }
    return true;
}

void create_ext2(void) {
    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, fs_signature, BLOCK_SIZE);
    write_blocks(&buf, BOOT_SECTOR, 1);

    struct EXT2Superblock sb;
    memset(&sb, 0, sizeof(sb));
    sb.s_inodes_count = GROUPS_COUNT * INODES_PER_GROUP;
    sb.s_blocks_count = DISK_SPACE / BLOCK_SIZE;
    sb.s_r_blocks_count = 0;

    uint32_t total_blocks = sb.s_blocks_count;
    uint32_t used_blocks = 148;

    sb.s_free_blocks_count = total_blocks > used_blocks ? total_blocks - used_blocks : 0;
    sb.s_free_inodes_count = sb.s_inodes_count - 1;
    sb.s_first_data_block = 1;
    sb.s_first_ino = 1;
    sb.s_blocks_per_group = BLOCKS_PER_GROUP;
    sb.s_frags_per_group = BLOCKS_PER_GROUP;
    sb.s_inodes_per_group = INODES_PER_GROUP;
    sb.s_magic = EXT2_SUPER_MAGIC;
    sb.s_prealloc_blocks = 0;
    sb.s_prealloc_dir_blocks = 0;
    memset(&buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, &sb, sizeof(sb));
    write_blocks(&buf, 1, 1);

    struct EXT2BlockGroupDescriptorTable *bgdt = (struct EXT2BlockGroupDescriptorTable *)buf.buf;
    memset(bgdt, 0, sizeof(*bgdt));
    for (uint32_t i = 0; i < GROUPS_COUNT; i++) {
        struct EXT2BlockGroupDescriptor *desc = &bgdt->table[i];
        if (i == 0) {
            desc->bg_block_bitmap = 3;
            desc->bg_inode_bitmap = 4;
            desc->bg_inode_table  = 5;
            desc->bg_free_blocks_count = BLOCKS_PER_GROUP - 22;
            desc->bg_free_inodes_count = INODES_PER_GROUP - 1;
            desc->bg_used_dirs_count = 1;
        } else {
            uint32_t base = i * BLOCKS_PER_GROUP;
            desc->bg_block_bitmap = base + 0;
            desc->bg_inode_bitmap = base + 1;
            desc->bg_inode_table  = base + 2;
            desc->bg_free_blocks_count = BLOCKS_PER_GROUP - 18;
            desc->bg_free_inodes_count = INODES_PER_GROUP;
            desc->bg_used_dirs_count = 0;
        }
    }
    write_blocks(&buf, 2, 1);

    memset(&buf, 0, BLOCK_SIZE);
    struct EXT2Inode *inodes = (struct EXT2Inode *)buf.buf;
    init_directory_table(&inodes[0], 1, 1);
    write_blocks(&buf, 5, 1);
    memset(&buf, 0, BLOCK_SIZE);
    for (uint32_t blk = 6; blk < 5 + INODES_TABLE_BLOCK_COUNT; blk++) {
        write_blocks(&buf, blk, 1);
    }

    memset(&buf, 0, BLOCK_SIZE);
    for (int b = 0; b < 22; b++) {
        ((uint8_t *)buf.buf)[b / 8] |= (1 << (b % 8));
    }
    write_blocks(&buf, 3, 1);
    memset(&buf, 0, BLOCK_SIZE);
    ((uint8_t *)buf.buf)[0] |= 0x01;
    write_blocks(&buf, 4, 1);

    for (uint32_t i = 1; i < GROUPS_COUNT; i++) {
        uint32_t base = i * BLOCKS_PER_GROUP;
        memset(&buf, 0, BLOCK_SIZE);
        for (int b = 0; b < 18; b++) {
            ((uint8_t *)buf.buf)[b / 8] |= (1 << (b % 8));
        }
        write_blocks(&buf, base + 0, 1);
        memset(&buf, 0, BLOCK_SIZE);
        write_blocks(&buf, base + 1, 1);
    }
}

void initialize_filesystem_ext2(void) {
    if (is_empty_storage()) {
        create_ext2();
    }
    struct BlockBuffer buf;
    read_blocks(&buf, 1, 1);
    memcpy(&superBlock, buf.buf, sizeof(superBlock));

    read_blocks(&buf, 2, 1);
    memcpy(&bgdtCache, buf.buf, sizeof(bgdtCache));
}

bool is_directory_empty(uint32_t inode) {
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
   
    uint32_t inode_table_block = bgdtCache.table[bgd].bg_inode_table;
    uint32_t block_index = inode_table_block + (local / INODES_PER_TABLE);
    struct BlockBuffer buf;
    read_blocks(&buf, block_index, 1);
    struct EXT2Inode *node = &((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE];

    if ((node->i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }

    uint32_t dir_block = node->i_block[0];
    read_blocks(&buf, dir_block, 1);
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf.buf;

    entry = get_next_directory_entry(entry);
    if (!entry) return true;
    entry = get_next_directory_entry(entry);
    if (!entry) return true;
    return (entry->inode == 0);
}

int8_t read_directory(struct EXT2DriverRequest *prequest) {
    if (prequest == NULL) return -1;
    uint32_t parent_inode = prequest->parent_inode;
    if (parent_inode == 0) {
        return -1;  // Parent indoe ga valid alias 0
    }
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    struct BlockBuffer buf;
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(&buf, parent_block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode *)buf.buf)[parent_local % INODES_PER_TABLE];
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return -1;  // Parent nya bukan folder (jaga jaga aja)
    }

    // Tambahan: Jika permintaan adalah baca seluruh isi direktori (".")
    if (prequest->name_len == 1 && prequest->name[0] == '.') {
        // Copy seluruh isi blok direktori ke buffer user
        uint32_t dir_block = parent_node->i_block[0];
        if (dir_block == 0) return -1;
        struct BlockBuffer dataBuf;
        read_blocks(&dataBuf, dir_block, 1);
        if (prequest->buffer_size < parent_node->i_size) return -1;
        memcpy(prequest->buf, dataBuf.buf, parent_node->i_size);
        return 0;
    }
    
    bool found = false;
    uint32_t entry_inode = 0;
    uint32_t entry_file_type = 0;
    uint32_t blocks = parent_node->i_blocks;
    for (uint32_t bi = 0; bi < blocks && !found; bi++) {
        uint32_t block_id = parent_node->i_block[bi];
        if (block_id == 0) continue;
        struct BlockBuffer dirBuf;
        read_blocks(&dirBuf, block_id, 1);
        uint32_t offset = 0;
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)((uint8_t *)dirBuf.buf + offset);
            if (entry->inode != 0) {
                uint16_t name_len = entry->name_len;
                if (name_len == prequest->name_len &&
                    memcmp(get_entry_name(entry), prequest->name, name_len) == 0) {
                    entry_inode = entry->inode;
                    entry_file_type = entry->file_type;
                    found = true;
                    break;
                }
            }
            if (entry->rec_len == 0) break;
            offset += entry->rec_len;
        }
    }
    if (!found) {
        return 2;  // Unchanged: 2 for "Folder tidak ditemukan pada parent folder"
    }
    if (entry_file_type != EXT2_FT_DIR) {
        return 1;  // Unchanged: 1 for "Bukan sebuah folder"
    }
    uint32_t target_inode = entry_inode;
    uint32_t target_bgd = inode_to_bgd(target_inode);
    uint32_t target_local = inode_to_local(target_inode);
    uint32_t target_itb = bgdtCache.table[target_bgd].bg_inode_table;
    uint32_t target_block_index = target_itb + (target_local / INODES_PER_TABLE);
    read_blocks(&buf, target_block_index, 1);
    struct EXT2Inode *target_node = &((struct EXT2Inode *)buf.buf)[target_local % INODES_PER_TABLE];
    if (target_node->i_blocks == 0) {
        return -1;  // Kalau block pada nodenya 0 alias gaada block
    }
    uint32_t dir_block = target_node->i_block[0];
    if (dir_block == 0) {
        return -1;  // Dir block null
    }
    struct BlockBuffer dataBuf;
    read_blocks(&dataBuf, dir_block, 1);
    if (prequest->buffer_size < target_node->i_size) {
        return -1;  // Kekecilan
    }
    memcpy(prequest->buf, dataBuf.buf, target_node->i_size);
    return 0;  
}

int8_t read(struct EXT2DriverRequest request) {
    uint32_t parent_inode = request.parent_inode;
    if (parent_inode == 0) {
        return -1; // Parent inode nya ga valid karena ga mungkin 0
    }
    
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    struct BlockBuffer buf;
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(&buf, parent_block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode *)buf.buf)[parent_local % INODES_PER_TABLE];
    
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return -1; // Parentnya bukan folder
    }
    
    bool found = false;
    uint32_t entry_inode = 0;
    uint32_t entry_file_type = 0;
    uint32_t blocks = parent_node->i_blocks;
    
    
    for (uint32_t bi = 0; bi < blocks && !found; bi++) {
        uint32_t block_id = parent_node->i_block[bi];
        if (block_id == 0) continue;
        struct BlockBuffer dirBuf;
        read_blocks(&dirBuf, block_id, 1);
        uint32_t offset = 0;
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)((uint8_t *)dirBuf.buf + offset);
            if (entry->inode != 0) {
                uint16_t name_len = entry->name_len;
                if (name_len == request.name_len &&
                    memcmp(get_entry_name(entry), request.name, name_len) == 0) {
                    entry_inode = entry->inode;
                    entry_file_type = entry->file_type;
                    found = true;
                    break;
                }
            }
            if (entry->rec_len == 0) break;
            offset += entry->rec_len;
        }
    }
    
    if (!found) {
        return 2; // File nya ga nemu di folde rparent 
    }
    
    if (entry_file_type != EXT2_FT_REG_FILE) {
        return 1; // Bukan File rek
    }
    
    uint32_t file_inode = entry_inode;
    uint32_t file_bgd = inode_to_bgd(file_inode);
    uint32_t file_local = inode_to_local(file_inode);
    uint32_t file_itb = bgdtCache.table[file_bgd].bg_inode_table;
    uint32_t file_block_index = file_itb + (file_local / INODES_PER_TABLE);
    read_blocks(&buf, file_block_index, 1);
    struct EXT2Inode *file_node = &((struct EXT2Inode *)buf.buf)[file_local % INODES_PER_TABLE];
    uint32_t file_size = file_node->i_size;
    
    if (request.buffer_size < file_size) {
        return -1; // Buffer size too small for file content
    }
    
    uint32_t to_read = file_size;
    uint32_t copied = 0;
    
    // Copy direct blocks
    for (uint32_t i = 0; i < 12 && to_read > 0; i++) {
        uint32_t block_id = file_node->i_block[i];
        if (block_id == 0) continue;
        struct BlockBuffer dataBuf;
        read_blocks(&dataBuf, block_id, 1);
        uint32_t copy_len = (to_read > BLOCK_SIZE) ? BLOCK_SIZE : to_read;
        memcpy((uint8_t *)request.buf + copied, dataBuf.buf, copy_len);
        copied += copy_len;
        to_read -= copy_len;
    }
    
    // Handle single indirect blocks
    if (to_read > 0 && file_node->i_block[12] != 0) {
        struct BlockBuffer indBuf;
        read_blocks(&indBuf, file_node->i_block[12], 1);
        uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
        for (uint32_t j = 0; j < BLOCK_SIZE/4 && to_read > 0; j++) {
            uint32_t block_id = ind_ptrs[j];
            if (block_id == 0) continue;
            struct BlockBuffer dataBuf;
            read_blocks(&dataBuf, block_id, 1);
            uint32_t copy_len = (to_read > BLOCK_SIZE) ? BLOCK_SIZE : to_read;
            memcpy((uint8_t *)request.buf + copied, dataBuf.buf, copy_len);
            copied += copy_len;
            to_read -= copy_len;
        }
    }
    
    // Handle double indirect blocks
    if (to_read > 0 && file_node->i_block[13] != 0) {
        struct BlockBuffer dblBuf;
        read_blocks(&dblBuf, file_node->i_block[13], 1);
        uint32_t *dbl_ptrs = (uint32_t *)dblBuf.buf;
        for (uint32_t k = 0; k < BLOCK_SIZE/4 && to_read > 0; k++) {
            uint32_t ind_block = dbl_ptrs[k];
            if (ind_block == 0) break;
            struct BlockBuffer indBuf;
            read_blocks(&indBuf, ind_block, 1);
            uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
            for (uint32_t l = 0; l < BLOCK_SIZE/4 && to_read > 0; l++) {
                uint32_t block_id = ind_ptrs[l];
                if (block_id == 0) continue;
                struct BlockBuffer dataBuf;
                read_blocks(&dataBuf, block_id, 1);
                uint32_t copy_len = (to_read > BLOCK_SIZE) ? BLOCK_SIZE : to_read;
                memcpy((uint8_t *)request.buf + copied, dataBuf.buf, copy_len);
                copied += copy_len;
                to_read -= copy_len;
            }
        }
    }
    
    return 0; // Operation successful
}

// Completely rewritten write function with safer logic
int8_t write(struct EXT2DriverRequest *request) {
    if (request == NULL) return -1;
    uint32_t parent_inode = request->parent_inode;
    if (parent_inode == 0) return 2;
    
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    struct BlockBuffer buf;
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(&buf, parent_block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode *)buf.buf)[parent_local % INODES_PER_TABLE];
    
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) return 2;
    
    uint32_t parent_block = parent_node->i_block[0];
    struct BlockBuffer parentDirBuf;
    read_blocks(&parentDirBuf, parent_block, 1);
    
    uint32_t offset = 0;
    uint32_t last_entry_offset = 0;
    struct EXT2DirectoryEntry *last_entry = NULL;
    
    while (offset < BLOCK_SIZE) {
        struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)((uint8_t *)parentDirBuf.buf + offset);
        
        if (entry->rec_len == 0 || 
            entry->rec_len < sizeof(struct EXT2DirectoryEntry) || 
            offset + entry->rec_len > BLOCK_SIZE) {
            break;
        }
        
        if (entry->inode != 0 && entry->name_len == request->name_len) {
            char *name = get_entry_name(entry);
            if (memcmp(name, request->name, request->name_len) == 0) {
                return 1;
            }
        }
        
        last_entry = entry;
        last_entry_offset = offset;
        offset += entry->rec_len;
    }
    
    if (last_entry == NULL) return -1;
    
    uint32_t new_inode = allocate_node();
    if (new_inode == 0) return -1;
    
    uint32_t new_bgd = inode_to_bgd(new_inode);
    uint32_t new_local = inode_to_local(new_inode);
    uint32_t new_itb = bgdtCache.table[new_bgd].bg_inode_table;
    uint32_t new_block_index = new_itb + (new_local / INODES_PER_TABLE);
    struct BlockBuffer newInodeBuf;
    read_blocks(&newInodeBuf, new_block_index, 1);
    struct EXT2Inode *new_node = &((struct EXT2Inode *)newInodeBuf.buf)[new_local % INODES_PER_TABLE];
    
    bool is_dir = (request->buffer_size == 0);
    
    if (is_dir) {
        init_directory_table(new_node, new_inode, parent_inode);
        bgdtCache.table[new_bgd].bg_used_dirs_count++;
    } else {
        new_node->i_mode = EXT2_S_IFREG;
        new_node->i_size = request->buffer_size;
        uint32_t blocks_needed = (request->buffer_size + BLOCK_SIZE - 1) / BLOCK_SIZE;
        new_node->i_blocks = blocks_needed;
        allocate_node_blocks(request->buf, new_node, new_bgd);
    }
    
    sync_node(new_node, new_inode);
    
    uint16_t needed_size = get_entry_record_len(request->name_len);
    uint16_t last_actual_size = get_entry_record_len(last_entry->name_len);
    
    if (last_entry->rec_len < last_actual_size + needed_size) {
        deallocate_node(new_inode);
        return -1;
    }
    
    uint32_t new_entry_offset = last_entry_offset + last_actual_size;
    struct EXT2DirectoryEntry *new_entry = (struct EXT2DirectoryEntry *)((uint8_t *)parentDirBuf.buf + new_entry_offset);
    
    new_entry->inode = new_inode;
    new_entry->name_len = request->name_len;
    new_entry->file_type = is_dir ? EXT2_FT_DIR : EXT2_FT_REG_FILE;
    new_entry->rec_len = last_entry->rec_len - last_actual_size;
    
    char *name_ptr = (char *)new_entry + sizeof(struct EXT2DirectoryEntry);
    for (uint8_t i = 0; i < request->name_len; i++) {
        name_ptr[i] = request->name[i];
    }
    
    last_entry->rec_len = last_actual_size;
    
    write_blocks(&parentDirBuf, parent_block, 1);
    sync_metadata();
    
    return 0;
}

void compact_directory(uint32_t parent_inode) {
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    struct BlockBuffer buf;
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(&buf, parent_block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode *)buf.buf)[parent_local % INODES_PER_TABLE];
    
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) return;
    
    uint32_t dir_block = parent_node->i_block[0];
    struct BlockBuffer dirBuf;
    read_blocks(&dirBuf, dir_block, 1);
    
    // Buffer untuk directory yang sudah di-compact
    struct BlockBuffer compactedBuf;
    memset(&compactedBuf, 0, BLOCK_SIZE);
    
    uint32_t src_offset = 0;
    uint32_t dst_offset = 0;
    
    // Scan semua entries
    while (src_offset < BLOCK_SIZE) {
        struct EXT2DirectoryEntry *src_entry = get_directory_entry(dirBuf.buf, src_offset);
        
        // Break jika rec_len tidak valid
        if (src_entry->rec_len == 0 || 
            src_offset + src_entry->rec_len > BLOCK_SIZE) {
            break;
        }
        
        // Skip entry yang kosong (inode == 0)
        if (src_entry->inode == 0) {
            src_offset += src_entry->rec_len;
            continue;
        }
        
        // Copy entry yang valid
        uint16_t actual_size = sizeof(struct EXT2DirectoryEntry) + src_entry->name_len;
        uint16_t aligned_size = (actual_size + 3) & ~3;
        
        struct EXT2DirectoryEntry *dst_entry = get_directory_entry(compactedBuf.buf, dst_offset);
        
        // Copy entry header
        dst_entry->inode = src_entry->inode;
        dst_entry->name_len = src_entry->name_len;
        dst_entry->file_type = src_entry->file_type;
        dst_entry->rec_len = aligned_size;
        
        // Copy nama
        char *src_name = get_entry_name(src_entry);
        char *dst_name = get_entry_name(dst_entry);
        memcpy(dst_name, src_name, src_entry->name_len);
        
        dst_offset += aligned_size;
        src_offset += src_entry->rec_len;
    }
    
    // Entry terakhir harus menggunakan sisa ruang di blok
    if (dst_offset > 0) {
        uint32_t last_entry_start = 0;
        uint32_t offset = 0;
        
        // Cari entry terakhir
        while (offset < dst_offset) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(compactedBuf.buf, offset);
            last_entry_start = offset;
            offset += entry->rec_len;
        }
        
        // Update rec_len entry terakhir untuk menggunakan sisa ruang
        struct EXT2DirectoryEntry *last_entry = get_directory_entry(compactedBuf.buf, last_entry_start);
        last_entry->rec_len = BLOCK_SIZE - last_entry_start;
    }
    
    // Tulis kembali directory yang sudah di-compact
    write_blocks(&compactedBuf, dir_block, 1);
}

int8_t delete(struct EXT2DriverRequest request) {
    uint32_t parent_inode = request.parent_inode;
    if (parent_inode == 0) {
        return -1; // Parent inode 0 alias ga vlaid
    }
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    struct BlockBuffer buf;
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(&buf, parent_block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode *)buf.buf)[parent_local % INODES_PER_TABLE];
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return -1; // Parent nya bukan folder (jaga jaga) 
    }
    bool found = false;
    uint32_t entry_block = 0;
    for (uint32_t bi = 0; bi < parent_node->i_blocks; bi++) {
        uint32_t block_id = parent_node->i_block[bi];
        if (block_id == 0) continue;
        struct BlockBuffer dirBuf;
        read_blocks(&dirBuf, block_id, 1);
        uint32_t offset = 0;
        struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)dirBuf.buf;
        while (offset < BLOCK_SIZE) {
            if (entry->inode != 0) {
                uint16_t name_len = entry->name_len;
                if (name_len == request.name_len &&
                    memcmp(get_entry_name(entry), request.name, name_len) == 0) {
                    found = true;
                    entry_block = block_id;
                    break;
                }
            }
            if (entry->rec_len == 0) break;
            offset += entry->rec_len;
            entry = get_next_directory_entry(entry);
            if (!entry) break;
        }
        if (found) break;
    }
    if (!found) {
        return 1; // Ga nemu foldernya di parent folder
    }
    struct BlockBuffer targetBuf;
    read_blocks(&targetBuf, entry_block, 1);
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)targetBuf.buf;
    uint32_t offset = 0;
    while (offset < BLOCK_SIZE) {
        if (entry->inode != 0) {
            uint16_t name_len = entry->name_len;
            if (name_len == request.name_len &&
                memcmp(get_entry_name(entry), request.name, name_len) == 0) {
                break;
            }
        }
        if (entry->rec_len == 0) break;
        offset += entry->rec_len;
        entry = get_next_directory_entry(entry);
        if (!entry) break;
    }
    if (!entry || entry->inode == 0) {
        return 1; // Entry not found - unchanged
    }
    bool is_dir = request.is_directory;
    if (is_dir) {
        if (entry->file_type != EXT2_FT_DIR) {
            return 1; // Bukan folder, kalalu ada mis match entry dengan flag dir
        }
        if (!is_directory_empty(entry->inode)) {
            // Directory is not empty, get target directory inode info
            uint32_t target_inode = entry->inode;
            uint32_t target_bgd = inode_to_bgd(target_inode);
            uint32_t target_local = inode_to_local(target_inode);
            uint32_t target_itb = bgdtCache.table[target_bgd].bg_inode_table;
            uint32_t target_block_index = target_itb + (target_local / INODES_PER_TABLE);
            
            struct BlockBuffer targetInodeBuf;
            read_blocks(&targetInodeBuf, target_block_index, 1);
            struct EXT2Inode *target_node = &((struct EXT2Inode *)targetInodeBuf.buf)[target_local % INODES_PER_TABLE];
            
            // Iterate through target directory blocks, not parent directory blocks
            for (uint32_t bi = 0; bi < target_node->i_blocks; bi++) {
                uint32_t block_id = target_node->i_block[bi];
                if (block_id == 0) continue;
                struct BlockBuffer dirBuf;
                read_blocks(&dirBuf, block_id, 1);
                uint32_t offset = 0;
                struct EXT2DirectoryEntry *sub_entry = (struct EXT2DirectoryEntry *)dirBuf.buf;
                while (offset < BLOCK_SIZE) {
                    if (sub_entry->inode != 0) {
                        // Skip "." and ".." entries
                        char *sub_name = get_entry_name(sub_entry);
                        if (!(sub_entry->name_len == 1 && sub_name[0] == '.') &&
                            !(sub_entry->name_len == 2 && sub_name[0] == '.' && sub_name[1] == '.')) {
                            // Recursively delete subdirectory or file
                            deallocate_node(sub_entry->inode);
                            sub_entry->inode = 0;
                        }
                    }
                    if (sub_entry->rec_len == 0) break;
                    offset += sub_entry->rec_len;
                    sub_entry = get_next_directory_entry(sub_entry);
                    if (!sub_entry) break;
                }
                write_blocks(&dirBuf, block_id, 1);
            }
            // Now delete the directory itself
            deallocate_node(entry->inode);
            entry->inode = 0;
            write_blocks(&targetBuf, entry_block, 1);
            compact_directory(request.parent_inode);
            sync_metadata();
            return 0; // Operation successful - directory deleted
        }
    } else {
        if (entry->file_type != EXT2_FT_REG_FILE) {
            return 1; // Bukan file, kalau ada mis match entry dengan flag file
        }
    }
    deallocate_node(entry->inode);
    entry->inode = 0;
    write_blocks(&targetBuf, entry_block, 1);
    compact_directory(request.parent_inode);
    sync_metadata();
    return 0; // Operation successful - unchanged
}

uint32_t allocate_node(void) {
    for (uint32_t i = 0; i < GROUPS_COUNT; i++) {
        if (bgdtCache.table[i].bg_free_inodes_count > 0) {
            struct BlockBuffer bmp;
            read_blocks(&bmp, bgdtCache.table[i].bg_inode_bitmap, 1);
            for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                if (bmp.buf[byte] != 0xFF) {
                    for (uint8_t bit = 0; bit < 8; bit++) {
                        uint32_t idx = byte * 8 + bit;
                        if (idx >= INODES_PER_GROUP) break;
                        if ((bmp.buf[byte] & (1 << bit)) == 0) {
                            bmp.buf[byte] |= (1 << bit);
                            write_blocks(&bmp, bgdtCache.table[i].bg_inode_bitmap, 1);
                            bgdtCache.table[i].bg_free_inodes_count--;
                            superBlock.s_free_inodes_count--;
                            sync_metadata();
                            return i * INODES_PER_GROUP + idx + 1;
                        }
                    }
                }
            }
        }
    }
    return 0;
}

void deallocate_node(uint32_t inode) {
    if (inode == 0) return;
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    struct BlockBuffer buf;
    uint32_t itb = bgdtCache.table[bg].bg_inode_table;
    uint32_t inode_block_index = itb + (local / INODES_PER_TABLE);
    read_blocks(&buf, inode_block_index, 1);
    struct EXT2Inode *node = &((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE];
    if ((node->i_mode & EXT2_S_IFDIR) != 0) {
        if (bgdtCache.table[bg].bg_used_dirs_count > 0) {
            bgdtCache.table[bg].bg_used_dirs_count--;
        }
    }
    uint32_t remain = node->i_blocks;
    for (uint32_t i = 0; i < 12 && remain > 0; i++) {
        uint32_t block_id = node->i_block[i];
        if (block_id != 0) {
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            struct BlockBuffer bmp;
            read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bmp.buf[off/8] &= ~(1 << (off % 8));
            write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
        }
        remain--;
    }
    if (remain > 0 && node->i_block[12] != 0) {
        struct BlockBuffer indBuf;
        read_blocks(&indBuf, node->i_block[12], 1);
        uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
        uint32_t count = (remain < BLOCK_SIZE/4) ? remain : (BLOCK_SIZE/4);
        for (uint32_t j = 0; j < count; j++) {
            uint32_t block_id = ind_ptrs[j];
            if (block_id != 0) {
                uint32_t grp = block_id / BLOCKS_PER_GROUP;
                uint32_t off = block_id % BLOCKS_PER_GROUP;
                struct BlockBuffer bmp;
                read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
                bmp.buf[off/8] &= ~(1 << (off % 8));
                write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
                bgdtCache.table[grp].bg_free_blocks_count++;
                superBlock.s_free_blocks_count++;
            }
        }
        {
            uint32_t block_id = node->i_block[12];
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            struct BlockBuffer bmp;
            read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bmp.buf[off/8] &= ~(1 << (off % 8));
            write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
        }
        remain = (remain > count) ? (remain - count) : 0;
    }
    if (remain > 0 && node->i_block[13] != 0) {
        struct BlockBuffer dblBuf;
        read_blocks(&dblBuf, node->i_block[13], 1);
        uint32_t *dbl_ptrs = (uint32_t *)dblBuf.buf;
        uint32_t total = remain;
        for (uint32_t k = 0; k < BLOCK_SIZE/4 && total > 0; k++) {
            uint32_t ind_block = dbl_ptrs[k];
            if (ind_block != 0) {
                struct BlockBuffer indBuf;
                read_blocks(&indBuf, ind_block, 1);
                uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
                uint32_t cnt = (total < BLOCK_SIZE/4) ? total : (BLOCK_SIZE/4);
                for (uint32_t l = 0; l < cnt; l++) {
                    uint32_t block_id = ind_ptrs[l];
                    if (block_id != 0) {
                        uint32_t grp = block_id / BLOCKS_PER_GROUP;
                        uint32_t off = block_id % BLOCKS_PER_GROUP;
                        struct BlockBuffer bmp;
                        read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
                        bmp.buf[off/8] &= ~(1 << (off % 8));
                        write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
                        bgdtCache.table[grp].bg_free_blocks_count++;
                        superBlock.s_free_blocks_count++;
                    }
                }
                {
                    uint32_t grp = ind_block / BLOCKS_PER_GROUP;
                    uint32_t off = ind_block % BLOCKS_PER_GROUP;
                    struct BlockBuffer bmp;
                    read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
                    bmp.buf[off/8] &= ~(1 << (off % 8));
                    write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
                    bgdtCache.table[grp].bg_free_blocks_count++;
                    superBlock.s_free_blocks_count++;
                }
                total -= cnt;
            }
        }
        {
            uint32_t block_id = node->i_block[13];
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            struct BlockBuffer bmp;
            read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bmp.buf[off/8] &= ~(1 << (off % 8));
            write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
        }
    }
    memset(&((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE], 0, sizeof(struct EXT2Inode));
    write_blocks(&buf, inode_block_index, 1);
    {
        struct BlockBuffer bmp;
        read_blocks(&bmp, bgdtCache.table[bg].bg_inode_bitmap, 1);
        uint32_t idx = local;
        bmp.buf[idx/8] &= ~(1 << (idx % 8));
        write_blocks(&bmp, bgdtCache.table[bg].bg_inode_bitmap, 1);
        bgdtCache.table[bg].bg_free_inodes_count++;
        superBlock.s_free_inodes_count++;
    }
    sync_metadata();
}

void deallocate_blocks(void *loc, uint32_t blocks) {
    uint32_t *addrs = (uint32_t *)loc;
    uint32_t to_free = blocks;
    for (uint32_t i = 0; i < 12 && to_free > 0; i++) {
        uint32_t block_id = addrs[i];
        if (block_id != 0) {
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            struct BlockBuffer bmp;
            read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bmp.buf[off/8] &= ~(1 << (off % 8));
            write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
        }
        to_free--;
    }
    sync_metadata();
}

uint32_t deallocate_block(uint32_t *locations, uint32_t blocks, struct BlockBuffer *bitmap, uint32_t depth, uint32_t *last_bgd, bool bgd_loaded) {
    if (locations == NULL || blocks == 0) {
        return *last_bgd;
    }

    struct BlockBuffer buf;
    uint32_t ptr_per_block = BLOCK_SIZE / sizeof(uint32_t);
    
    if (depth == 0) {
        for (uint32_t i = 0; i < blocks; i++) {
            if (locations[i] == 0) continue;
            
            uint32_t block_id = locations[i];
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            
            if (!bitmap || grp != *last_bgd) {
                if (bitmap) {
                    write_blocks(bitmap, bgdtCache.table[*last_bgd].bg_block_bitmap, 1);
                }
                *last_bgd = grp;
                read_blocks(&buf, bgdtCache.table[grp].bg_block_bitmap, 1);
                bitmap = &buf;
            }
            
            bitmap->buf[off/8] &= ~(1 << (off % 8));
            
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
            
            locations[i] = 0;
        }
    } else if (depth == 1) {
        for (uint32_t i = 0; i < blocks && locations[i] != 0; i++) {
            read_blocks(&buf, locations[i], 1);
            uint32_t *ind_ptrs = (uint32_t *)buf.buf;
            
            uint32_t count = (blocks > ptr_per_block) ? ptr_per_block : blocks;
            deallocate_block(ind_ptrs, count, bitmap, 0, last_bgd, bgd_loaded);
            
            uint32_t block_id = locations[i];
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            
            if (!bitmap || grp != *last_bgd) {
                if (bitmap) {
                    write_blocks(bitmap, bgdtCache.table[*last_bgd].bg_block_bitmap, 1);
                }
                *last_bgd = grp;
                read_blocks(&buf, bgdtCache.table[grp].bg_block_bitmap, 1);
                bitmap = &buf;
            }
            
            bitmap->buf[off/8] &= ~(1 << (off % 8));
            
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
            
            locations[i] = 0;
        }
    } else if (depth == 2) {
        for (uint32_t i = 0; i < blocks && locations[i] != 0; i++) {
            read_blocks(&buf, locations[i], 1);
            uint32_t *dbl_ptrs = (uint32_t *)buf.buf;
            
            for (uint32_t j = 0; j < ptr_per_block && dbl_ptrs[j] != 0; j++) {
                uint32_t remain = (blocks > (j+1)*ptr_per_block) ? ptr_per_block : (blocks - j*ptr_per_block);
                if (remain == 0) break;
                
                deallocate_block(&dbl_ptrs[j], 1, bitmap, 1, last_bgd, bgd_loaded);
            }
            
            uint32_t block_id = locations[i];
            uint32_t grp = block_id / BLOCKS_PER_GROUP;
            uint32_t off = block_id % BLOCKS_PER_GROUP;
            
            if (!bitmap || grp != *last_bgd) {
                if (bitmap) {
                    write_blocks(bitmap, bgdtCache.table[*last_bgd].bg_block_bitmap, 1);
                }
                *last_bgd = grp;
                read_blocks(&buf, bgdtCache.table[grp].bg_block_bitmap, 1);
                bitmap = &buf;
            }
            
            bitmap->buf[off/8] &= ~(1 << (off % 8));
            
            bgdtCache.table[grp].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
            
            locations[i] = 0;
        }
    }
    
    if (bitmap) {
        write_blocks(bitmap, bgdtCache.table[*last_bgd].bg_block_bitmap, 1);
    }
    
    return *last_bgd;
}

void allocate_node_blocks(void *ptr, struct EXT2Inode *node, uint32_t prefered_bgd) {
    uint8_t *data = (uint8_t *)ptr;
    uint32_t blocks_needed = node->i_blocks;
    uint32_t allocated = 0;
    for (uint32_t i = 0; i < 12 && allocated < blocks_needed; i++) {
        bool found = false;
        for (uint32_t bg = prefered_bgd; bg < GROUPS_COUNT && !found; bg++) {
            if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                struct BlockBuffer bmp;
                read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                    if (bmp.buf[byte] != 0xFF) {
                        for (uint8_t bit = 0; bit < 8; bit++) {
                            uint32_t bit_idx = byte * 8 + bit;
                            if (bit_idx >= BLOCKS_PER_GROUP) break;
                            if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                bmp.buf[byte] |= (1 << bit);
                                write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                bgdtCache.table[bg].bg_free_blocks_count--;
                                superBlock.s_free_blocks_count--;
                                uint32_t block_num = bg * BLOCKS_PER_GROUP + bit_idx;
                                node->i_block[i] = block_num;
                                struct BlockBuffer dataBuf;
                                memset(&dataBuf, 0, BLOCK_SIZE);
                                uint32_t to_copy = (allocated == blocks_needed - 1) ? (node->i_size % BLOCK_SIZE) : BLOCK_SIZE;
                                if (to_copy == 0) to_copy = BLOCK_SIZE;
                                memcpy(dataBuf.buf, data + allocated * BLOCK_SIZE, to_copy);
                                write_blocks(&dataBuf, block_num, 1);
                                allocated++;
                                found = true;
                                break;
                            }
                        }
                    }
                    if (found) break;
                }
            }
        }
        if (!found) break;
    }
    if (allocated < blocks_needed) {
        uint32_t pointer_block = 0;
        bool found = false;
        for (uint32_t bg = prefered_bgd; bg < GROUPS_COUNT && !found; bg++) {
            if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                struct BlockBuffer bmp;
                read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                    if (bmp.buf[byte] != 0xFF) {
                        for (uint8_t bit = 0; bit < 8; bit++) {
                            uint32_t bit_idx = byte * 8 + bit;
                            if (bit_idx >= BLOCKS_PER_GROUP) break;
                            if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                bmp.buf[byte] |= (1 << bit);
                                write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                bgdtCache.table[bg].bg_free_blocks_count--;
                                superBlock.s_free_blocks_count--;
                                pointer_block = bg * BLOCKS_PER_GROUP + bit_idx;
                                node->i_block[12] = pointer_block;
                                found = true;
                                break;
                            }
                        }
                    }
                    if (found) break;
                }
            }
        }
        if (pointer_block != 0) {
            struct BlockBuffer ptrBuf;
            memset(&ptrBuf, 0, BLOCK_SIZE);
            uint32_t ptr_idx = 0;
            while (allocated < blocks_needed && ptr_idx < BLOCK_SIZE/4) {
                bool found2 = false;
                for (uint32_t bg = prefered_bgd; bg < GROUPS_COUNT && !found2; bg++) {
                    if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                        struct BlockBuffer bmp;
                        read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                        for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                            if (bmp.buf[byte] != 0xFF) {
                                for (uint8_t bit = 0; bit < 8; bit++) {
                                    uint32_t bit_idx = byte * 8 + bit;
                                    if (bit_idx >= BLOCKS_PER_GROUP) break;
                                    if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                        bmp.buf[byte] |= (1 << bit);
                                        write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                        bgdtCache.table[bg].bg_free_blocks_count--;
                                        superBlock.s_free_blocks_count--;
                                        uint32_t block_num = bg * BLOCKS_PER_GROUP + bit_idx;
                                        ptrBuf.buf[ptr_idx*4] = (uint8_t)(block_num & 0xFF);
                                        ptrBuf.buf[ptr_idx*4 + 1] = (uint8_t)((block_num >> 8) & 0xFF);
                                        ptrBuf.buf[ptr_idx*4 + 2] = (uint8_t)((block_num >> 16) & 0xFF);
                                        ptrBuf.buf[ptr_idx*4 + 3] = (uint8_t)((block_num >> 24) & 0xFF);
                                        struct BlockBuffer dataBuf;
                                        memset(&dataBuf, 0, BLOCK_SIZE);
                                        uint32_t to_copy = (allocated == blocks_needed - 1) ? (node->i_size % BLOCK_SIZE) : BLOCK_SIZE;
                                        if (to_copy == 0) to_copy = BLOCK_SIZE;
                                        memcpy(dataBuf.buf, data + allocated * BLOCK_SIZE, to_copy);
                                        write_blocks(&dataBuf, block_num, 1);
                                        allocated++;
                                        ptr_idx++;
                                        found2 = true;
                                        break;
                                    }
                                }
                            }
                            if (found2) break;
                        }
                    }
                }
                if (!found2) break;
            }
            write_blocks(&ptrBuf, pointer_block, 1);
        }
    }
    if (allocated < blocks_needed) {
        uint32_t dbl_block = 0;
        bool found = false;
        for (uint32_t bg = prefered_bgd; bg < GROUPS_COUNT && !found; bg++) {
            if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                struct BlockBuffer bmp;
                read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                    if (bmp.buf[byte] != 0xFF) {
                        for (uint8_t bit = 0; bit < 8; bit++) {
                            uint32_t bit_idx = byte * 8 + bit;
                            if (bit_idx >= BLOCKS_PER_GROUP) break;
                            if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                bmp.buf[byte] |= (1 << bit);
                                write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                bgdtCache.table[bg].bg_free_blocks_count--;
                                superBlock.s_free_blocks_count--;
                                dbl_block = bg * BLOCKS_PER_GROUP + bit_idx;
                                node->i_block[13] = dbl_block;
                                found = true;
                                break;
                            }
                        }
                    }
                    if (found) break;
                }
            }
        }
        if (dbl_block != 0) {
            struct BlockBuffer dblBuf;
            memset(&dblBuf, 0, BLOCK_SIZE);
            uint32_t dbl_idx = 0;
            while (allocated < blocks_needed && dbl_idx < BLOCK_SIZE/4) {
                uint32_t ind_block = 0;
                bool found2 = false;
                for (uint32_t bg = prefered_bgd; bg < GROUPS_COUNT && !found2; bg++) {
                    if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                        struct BlockBuffer bmp;
                        read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                        for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                            if (bmp.buf[byte] != 0xFF) {
                                for (uint8_t bit = 0; bit < 8; bit++) {
                                    uint32_t bit_idx = byte * 8 + bit;
                                    if (bit_idx >= BLOCKS_PER_GROUP) break;
                                    if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                        bmp.buf[byte] |= (1 << bit);
                                        write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                        bgdtCache.table[bg].bg_free_blocks_count--;
                                        superBlock.s_free_blocks_count--;
                                        ind_block = bg * BLOCKS_PER_GROUP + bit_idx;
                                        dblBuf.buf[dbl_idx*4] = (uint8_t)(ind_block & 0xFF);
                                        dblBuf.buf[dbl_idx*4 + 1] = (uint8_t)((ind_block >> 8) & 0xFF);
                                        dblBuf.buf[dbl_idx*4 + 2] = (uint8_t)((ind_block >> 16) & 0xFF);
                                        dblBuf.buf[dbl_idx*4 + 3] = (uint8_t)((ind_block >> 24) & 0xFF);
                                        found2 = true;
                                        break;
                                    }
                                }
                            }
                            if (found2) break;
                        }
                    }
                }
                if (!found2) break;
                struct BlockBuffer ptrBuf;
                memset(&ptrBuf, 0, BLOCK_SIZE);
                uint32_t ptr_idx = 0;
                while (allocated < blocks_needed && ptr_idx < BLOCK_SIZE/4) {
                    bool found3 = false;
                    for (uint32_t bg = prefered_bgd; bg < GROUPS_COUNT && !found3; bg++) {
                        if (bgdtCache.table[bg].bg_free_blocks_count > 0) {
                            struct BlockBuffer bmp;
                            read_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                            for (uint32_t byte = 0; byte < BLOCK_SIZE; byte++) {
                                if (bmp.buf[byte] != 0xFF) {
                                    for (uint8_t bit = 0; bit < 8; bit++) {
                                        uint32_t bit_idx = byte * 8 + bit;
                                        if (bit_idx >= BLOCKS_PER_GROUP) break;
                                        if ((bmp.buf[byte] & (1 << bit)) == 0) {
                                            bmp.buf[byte] |= (1 << bit);
                                            write_blocks(&bmp, bgdtCache.table[bg].bg_block_bitmap, 1);
                                            bgdtCache.table[bg].bg_free_blocks_count--;
                                            superBlock.s_free_blocks_count--;
                                            uint32_t block_num = bg * BLOCKS_PER_GROUP + bit_idx;
                                            ptrBuf.buf[ptr_idx*4] = (uint8_t)(block_num & 0xFF);
                                            ptrBuf.buf[ptr_idx*4 + 1] = (uint8_t)((block_num >> 8) & 0xFF);
                                            ptrBuf.buf[ptr_idx*4 + 2] = (uint8_t)((block_num >> 16) & 0xFF);
                                            ptrBuf.buf[ptr_idx*4 + 3] = (uint8_t)((block_num >> 24) & 0xFF);
                                            struct BlockBuffer dataBuf;
                                            memset(&dataBuf, 0, BLOCK_SIZE);
                                            uint32_t to_copy = (allocated == blocks_needed - 1) ? (node->i_size % BLOCK_SIZE) : BLOCK_SIZE;
                                            if (to_copy == 0) to_copy = BLOCK_SIZE;
                                            memcpy(dataBuf.buf, data + allocated * BLOCK_SIZE, to_copy);
                                            write_blocks(&dataBuf, block_num, 1);
                                            allocated++;
                                            ptr_idx++;
                                            found3 = true;
                                            break;
                                        }
                                    }
                                }
                                if (found3) break;
                            }
                        }
                    }
                    if (!found3) break;
                }
                write_blocks(&ptrBuf, ind_block, 1);
                dbl_idx++;
            }
            write_blocks(&dblBuf, dbl_block, 1);
        }
    }
    sync_metadata();
}

void sync_node(struct EXT2Inode *node, uint32_t inode) {
    if (inode == 0 || node == NULL) return;
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t itb = bgdtCache.table[bg].bg_inode_table;
    uint32_t inode_block_index = itb + (local / INODES_PER_TABLE);
    struct BlockBuffer buf;
    read_blocks(&buf, inode_block_index, 1);
    ((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE] = *node;
    write_blocks(&buf, inode_block_index, 1);
}

// Debug Purposes
uint32_t get_inode_for_path(const char *path) {
    if (!path || path[0] != '/') return 0;
    if (path[1] == '\0') return 1; // root inode is 1

    char temp[64];
    uint32_t current_inode = 1;
    const char *start = path + 1;
    const char *end = start;

    while (*start) {
        while (*end && *end != '/') end++;

        int len = end - start;
        if (len <= 0 || len > 64) return 0;
        memcpy(temp, start, len);
        temp[len] = 0;

        struct EXT2DriverRequest req = {
            .buf = NULL,
            .name = temp,
            .name_len = len,
            .parent_inode = current_inode,
            .buffer_size = 0,
            .is_directory = true
        };

        struct BlockBuffer buf;
        if (read_directory(&req) != 0) return 0;

        struct EXT2Inode *inode;
        uint32_t bgd = inode_to_bgd(current_inode);
        uint32_t local = inode_to_local(current_inode);
        uint32_t itb = bgdtCache.table[bgd].bg_inode_table;
        read_blocks(&buf, itb + (local / INODES_PER_TABLE), 1);
        inode = &((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE];

        bool found = false;
        for (uint32_t i = 0; i < inode->i_blocks && !found; i++) {
            uint32_t block = inode->i_block[i];
            if (block == 0) continue;
            struct BlockBuffer dirBuf;
            read_blocks(&dirBuf, block, 1);
            uint32_t offset = 0;
            while (offset < BLOCK_SIZE) {
                struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)(dirBuf.buf + offset);
                if (entry->inode != 0 &&
                    entry->name_len == len &&
                    memcmp(get_entry_name(entry), temp, len) == 0) {
                    current_inode = entry->inode;
                    found = true;
                    break;
                }
                if (entry->rec_len == 0) break;
                offset += entry->rec_len;
            }
        }

        if (!found) return 0;
        if (*end == '/') end++;
        start = end;
    }

    return current_inode;
}

bool get_inode(uint32_t inode, struct EXT2Inode *out_node, struct BlockBuffer *buffer) {
    if (inode == 0) return false;
    
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t itb = bgdtCache.table[bgd].bg_inode_table;
    uint32_t block_index = itb + (local / INODES_PER_TABLE);
    
    read_blocks(buffer, block_index, 1);
    *out_node = ((struct EXT2Inode *)buffer->buf)[local % INODES_PER_TABLE];
    
    return true;
}

bool ext2_rename_dir(uint32_t parent_inode,
                     const char *old_name,
                     const char *new_name)
{
    (void)old_name;
    (void)new_name;
    
    // ✅ QUICK FIX: Manual check dan re-init bgdtCache jika perlu
    if (bgdtCache.table[0].bg_inode_table == 0) {
        // Re-initialize bgdtCache
        struct BlockBuffer buf;
        read_blocks(&buf, 2, 1);
        memcpy(&bgdtCache, buf.buf, sizeof(bgdtCache));
        
        // Jika masih 0, berarti filesystem corrupt atau belum dibuat
        if (bgdtCache.table[0].bg_inode_table == 0) {
            return false;
        }
    }
    // Debug: cek nilai parent_inode
    if (parent_inode == 0 || parent_inode > 1000) {
        return false;
    }
    
    // 1. Cari bgd & offset inode parent
    uint32_t parent_bgd   = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    
    // ✅ DEBUG: Print bgd dan local values
    // Set breakpoint here dan cek values di debugger:
    // - parent_inode (should be valid, e.g., 1 for root)
    // - parent_bgd (should be 0 for root)
    // - parent_local (should be 0 for root)
    
    // Debug: cek nilai bgd dan local
    if (parent_bgd >= GROUPS_COUNT) {
        return false;
    }
    
    // ✅ DEBUG: Check bgdtCache initialization
    uint32_t itb = bgdtCache.table[parent_bgd].bg_inode_table;
    
    // Set breakpoint here dan cek:
    // - bgdtCache.table[0].bg_inode_table (should be 5 for group 0)
    // - bgdtCache.table[parent_bgd].bg_inode_table
    
    if (itb == 0) {
        // ✅ PERBAIKAN: bgdtCache tidak terinisialisasi dengan benar
        return false;
    }
    
    uint32_t block_index = itb + (parent_local / INODES_PER_TABLE);
    
    // ✅ DEBUG: Print block_index calculation
    // Set breakpoint here dan cek:
    // - itb (should be 5 for group 0)
    // - parent_local / INODES_PER_TABLE (should be 0 for first inode table block)
    // - block_index (should be 5 for root inode)
    
    // ✅ TAMBAHAN: Validasi block_index
    if (block_index == 0 || block_index > 10000) {
        return false;
    }
        struct BlockBuffer buf;
    // 2. Baca block yang berisi tabel inode
    read_blocks(&buf, block_index, 1);
    struct EXT2Inode *parent_node =
        &((struct EXT2Inode*)buf.buf)[parent_local % INODES_PER_TABLE];
    
    // ✅ TAMBAHAN: Validasi i_mode dulu sebelum i_size
    if (parent_node->i_mode == 0 || parent_node->i_mode == 0xFFFF) {
        // Inode kosong atau corrupt
        return false;
    }
    
    // Debug: cek i_mode dan i_size
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }
    
    // ✅ PERBAIKAN: Validasi i_size yang lebih fleksibel
    if (parent_node->i_size == 0 || parent_node->i_size > BLOCK_SIZE * 16) {
        // Direktori kosong atau terlalu besar (suspect)
        return false;
    }
    
    struct BlockBuffer bl[2] = {0};
    struct EXT2DriverRequest req = {
        .buf = bl,
        .parent_inode = parent_inode,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = 1,
        .name = "."
    };
    
    if (read_directory(&req) != 0) return false;
    
    // 2. Cari entry yang akan di-rename
    uint32_t old_entry_offset = 0;
    struct EXT2DirectoryEntry *old_entry = NULL;
    bool found_old = false;
    
    uint32_t offset = get_dir_first_child_offset(req.buf);
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(req.buf, offset);
        if (entry->rec_len == 0) break;
        
        if (entry->inode != 0 && 
            entry->name_len == strlen(old_name) &&
            strncmp(get_entry_name(entry), old_name, strlen(old_name)) == 0) {
            old_entry = entry;
            old_entry_offset = offset;
            found_old = true;
            break;
        }
        offset += entry->rec_len;
    }
    
    if (!found_old) return false;
    
    // 3. Hitung ruang yang dibutuhkan untuk nama baru
    uint16_t new_entry_size = get_entry_record_len(strlen(new_name));
    
    // 4. Cari tempat kosong yang cukup
    offset = get_dir_first_child_offset(req.buf);
    uint32_t available_space = 0;
    uint32_t insert_offset = 0;
    struct EXT2DirectoryEntry *insert_after = NULL;
    bool found_space = false;
    
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(req.buf, offset);
        if (entry->rec_len == 0) break;
        
        // Skip entry yang akan di-rename (jangan hitung sebagai ruang kosong)
        if (offset == old_entry_offset) {
            offset += entry->rec_len;
            continue;
        }
        
        if (entry->inode != 0) {
            // Entry yang valid - hitung sisa ruang setelah entry ini
            uint16_t actual_size = get_entry_record_len(entry->name_len);
            available_space = entry->rec_len - actual_size;
            
            if (available_space >= new_entry_size) {
                // Ada ruang cukup setelah entry ini
                insert_after = entry;
                insert_offset = offset + actual_size;
                found_space = true;
                break;
            }
        } else {
            // Entry kosong - bisa digunakan langsung
            if (entry->rec_len >= new_entry_size) {
                insert_after = NULL; // Insert di awal ruang kosong
                insert_offset = offset;
                found_space = true;
                break;
            }
        }
        
        offset += entry->rec_len;
    }
    
    // 5. Jika tidak ada ruang, return false
    if (!found_space) {
        return false;
    }
    
    // 6. Simpan data entry lama (kecuali nama)
    uint32_t saved_inode = old_entry->inode;
    uint8_t saved_file_type = old_entry->file_type;
    
    // 7. Buat entry baru di tempat yang ditemukan
    struct EXT2DirectoryEntry *new_entry = get_directory_entry(req.buf, insert_offset);
    new_entry->inode = saved_inode;
    new_entry->name_len = strlen(new_name);
    new_entry->file_type = saved_file_type;
    new_entry->rec_len = new_entry_size;
    
    // Copy nama baru
    char *new_name_ptr = get_entry_name(new_entry);
    memcpy(new_name_ptr, new_name, strlen(new_name));
    
    // 8. Update rec_len entry sebelumnya jika perlu
    if (insert_after != NULL) {
        uint16_t actual_size = get_entry_record_len(insert_after->name_len);
        insert_after->rec_len = actual_size;
        
        // Update rec_len entry baru untuk menggunakan sisa ruang
        uint32_t remaining_space = available_space - new_entry_size;
        new_entry->rec_len = new_entry_size + remaining_space;
    }
    
    // 9. Hapus entry lama (mark sebagai kosong)
    old_entry->inode = 0;
    // rec_len tetap sama untuk menjaga konsistensi struktur
    
    // 10. Tulis kembali directory block
    struct BlockBuffer writeBuf = {0};
    memcpy(writeBuf.buf, req.buf, BLOCK_SIZE);
    write_blocks(&writeBuf, parent_node->i_block[0], 1);
    
    // 11. Lakukan compaction untuk membersihkan entry kosong
    compact_directory(parent_inode);
    return true;
}

bool ext2_move_dir(uint32_t parent_inode,
                     const char *src,
                     const char *dst){
    
    // ✅ QUICK FIX: Manual check dan re-init bgdtCache jika perlu
    if (bgdtCache.table[0].bg_inode_table == 0) {
        // Re-initialize bgdtCache
        struct BlockBuffer buf;
        read_blocks(&buf, 2, 1);
        memcpy(&bgdtCache, buf.buf, sizeof(bgdtCache));
        
        // Jika masih 0, berarti filesystem corrupt atau belum dibuat
        if (bgdtCache.table[0].bg_inode_table == 0) {
            return false;
        }
    }
    
    // Debug: cek nilai parent_inode
    if (parent_inode == 0 || parent_inode > 1000) {
        return false;
    }
    
    // 1. Validasi parent directory
    uint32_t parent_bgd   = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    
    if (parent_bgd >= GROUPS_COUNT) {
        return false;
    }
    
    uint32_t itb = bgdtCache.table[parent_bgd].bg_inode_table;
    if (itb == 0) {
        return false;
    }
    
    uint32_t block_index = itb + (parent_local / INODES_PER_TABLE);
    if (block_index == 0 || block_index > 10000) {
        return false;
    }
    
    struct BlockBuffer buf;
    read_blocks(&buf, block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode*)buf.buf)[parent_local % INODES_PER_TABLE];
    
    if (parent_node->i_mode == 0 || parent_node->i_mode == 0xFFFF) {
        return false;
    }
    
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }
    
    if (parent_node->i_size == 0 || parent_node->i_size > BLOCK_SIZE * 16) {
        return false;
    }
    
    // 2. Cari source directory dalam parent
    struct BlockBuffer bl[2] = {0};
    struct EXT2DriverRequest req = {
        .buf = bl,
        .parent_inode = parent_inode,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = 1,
        .name = "."
    };
    
    if (read_directory(&req) != 0) return false;
    
    // uint32_t src_entry_offset = 0;
    struct EXT2DirectoryEntry *src_entry = NULL;
    bool found_src = false;
    
    uint32_t offset = get_dir_first_child_offset(req.buf);
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(req.buf, offset);
        if (entry->rec_len ==  0) break;
        
        if (entry->inode != 0 && 
            entry->name_len == strlen(src) &&
            strncmp(get_entry_name(entry), src, strlen(src)) == 0) {
            src_entry = entry;
            // src_entry_offset = offset;
            found_src = true;
            break;
        }
        offset += entry->rec_len;
    }
    
    if (!found_src) return false;
    
    // Validasi bahwa src adalah direktori
    if (src_entry->file_type != EXT2_FT_DIR) {
        return false;
    }
    
    // 3. Cari destination directory dalam parent yang sama
    // uint32_t dst_entry_offset = 0;
    struct EXT2DirectoryEntry *dst_entry = NULL;
    bool found_dst = false;
    
    offset = get_dir_first_child_offset(req.buf);
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(req.buf, offset);
        if (entry->rec_len == 0) break;
        
        if (entry->inode != 0 && 
            entry->name_len == strlen(dst) &&
            strncmp(get_entry_name(entry), dst, strlen(dst)) == 0) {
            dst_entry = entry;
            // dst_entry_offset = offset;
            found_dst = true;
            break;
        }
        offset += entry->rec_len;
    }
    
    if (!found_dst) return false;
    
    // Validasi bahwa dst adalah direktori
    if (dst_entry->file_type != EXT2_FT_DIR) {
        return false;
    }
    
    // 4. Simpan informasi src directory untuk dipindahkan
    uint32_t src_inode = src_entry->inode;
    uint8_t src_name_len = src_entry->name_len;
    char src_name[256];
    memcpy(src_name, get_entry_name(src_entry), src_name_len);
    src_name[src_name_len] = '\0';
    
    uint32_t dst_inode = dst_entry->inode;
    
    // 5. Baca destination directory untuk mencari ruang kosong
    struct BlockBuffer dst_bl[2] = {0};
    struct EXT2DriverRequest dst_req = {
        .buf = dst_bl,
        .parent_inode = dst_inode,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = 1,
        .name = "."
    };
    
    if (read_directory(&dst_req) != 0) return false;
    
    // 6. Cari ruang kosong di destination directory
    uint16_t new_entry_size = get_entry_record_len(src_name_len);
    uint32_t available_space = 0;
    uint32_t insert_offset = 0;
    struct EXT2DirectoryEntry *insert_after = NULL;
    bool found_space = false;

    offset = get_dir_first_child_offset(dst_req.buf);
    struct EXT2DirectoryEntry *last_valid_entry = NULL;
    uint32_t last_valid_offset = 0;

    // Scan semua entry untuk mencari ruang kosong
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(dst_req.buf, offset);
        
        // Validasi entry
        if (entry->rec_len == 0 || 
            entry->rec_len < sizeof(struct EXT2DirectoryEntry) ||
            offset + entry->rec_len > BLOCK_SIZE * BLOCK_COUNT) {
            break;
        }
        
        // Cek apakah nama sudah ada di destination
        if (entry->inode != 0 && 
            entry->name_len == src_name_len &&
            strncmp(get_entry_name(entry), src_name, src_name_len) == 0) {
            // Nama sudah ada di destination
            return false;
        }
        
        if (entry->inode != 0) {
            // Entry yang valid - simpan sebagai kandidat terakhir
            last_valid_entry = entry;
            last_valid_offset = offset;
            
            // Hitung sisa ruang setelah entry ini
            uint16_t actual_size = get_entry_record_len(entry->name_len);
            available_space = entry->rec_len - actual_size;
            
            if (available_space >= new_entry_size) {
                // Ada ruang cukup setelah entry ini
                insert_after = entry;
                insert_offset = offset + actual_size;
                found_space = true;
                break;
            }
        } else {
            // Entry kosong - bisa digunakan langsung
            if (entry->rec_len >= new_entry_size) {
                insert_after = NULL; // Insert di awal ruang kosong
                insert_offset = offset;
                available_space = entry->rec_len;
                found_space = true;
                break;
            }
        }
        
        offset += entry->rec_len;
    }

    // ✅ PERBAIKAN UTAMA: Jika belum menemukan ruang, cek entry terakhir yang valid
    if (!found_space && last_valid_entry != NULL) {
        // Hitung actual size dari entry terakhir
        uint16_t actual_size = get_entry_record_len(last_valid_entry->name_len);
        uint32_t current_available = last_valid_entry->rec_len - actual_size;
        
        if (current_available >= new_entry_size) {
            // Ada ruang cukup di entry terakhir
            insert_after = last_valid_entry;
            insert_offset = last_valid_offset + actual_size;
            available_space = current_available;
            found_space = true;
        }
    }

    // ✅ ALTERNATIF: Jika masih belum ketemu, cari space di akhir directory
    if (!found_space) {
        // Hitung total space yang sudah digunakan
        uint32_t used_space = 0;
        offset = 0;
        
        while (offset < BLOCK_SIZE * BLOCK_COUNT) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(dst_req.buf, offset);
            
            if (entry->rec_len == 0 || 
                offset + entry->rec_len > BLOCK_SIZE * BLOCK_COUNT) {
                break;
            }
            
            if (entry->inode != 0) {
                // Entry valid - hitung space yang benar-benar dibutuhkan
                uint16_t actual_size = get_entry_record_len(entry->name_len);
                used_space += actual_size;
                last_valid_entry = entry;
                last_valid_offset = offset;
            }
            
            offset += entry->rec_len;
        }
        
        // Cek apakah ada ruang di akhir block
        uint32_t remaining_space = (BLOCK_SIZE * BLOCK_COUNT) - used_space;
        
        if (remaining_space >= new_entry_size && last_valid_entry != NULL) {
            // Ada ruang cukup di akhir directory
            uint16_t actual_size = get_entry_record_len(last_valid_entry->name_len);
            insert_after = last_valid_entry;
            insert_offset = last_valid_offset + actual_size;
            available_space = remaining_space;
            found_space = true;
            
            // Adjust rec_len dari entry terakhir ke ukuran sebenarnya
            last_valid_entry->rec_len = actual_size;
        }
    }

    if (!found_space) {
        return false;
    }
    // 7. Update parent pointer di src directory ("..") untuk menunjuk ke dst
    uint32_t src_bgd = inode_to_bgd(src_inode);
    uint32_t src_local = inode_to_local(src_inode);
    uint32_t src_itb = bgdtCache.table[src_bgd].bg_inode_table;
    uint32_t src_block_index = src_itb + (src_local / INODES_PER_TABLE);
    
    struct BlockBuffer src_inode_buf;
    read_blocks(&src_inode_buf, src_block_index, 1);
    struct EXT2Inode *src_dir_node = &((struct EXT2Inode*)src_inode_buf.buf)[src_local % INODES_PER_TABLE];
    
    // Baca directory block dari src untuk update ".."
    struct BlockBuffer src_dir_buf;
    read_blocks(&src_dir_buf, src_dir_node->i_block[0], 1);
    
    // Update ".." entry untuk menunjuk ke dst_inode
    struct EXT2DirectoryEntry *dot_entry = (struct EXT2DirectoryEntry *)src_dir_buf.buf;
    struct EXT2DirectoryEntry *dotdot_entry = get_next_directory_entry(dot_entry);
    if (dotdot_entry && dotdot_entry->name_len == 2) {
        dotdot_entry->inode = dst_inode;
        write_blocks(&src_dir_buf, src_dir_node->i_block[0], 1);
    }
    
    // 8. Buat entry baru di destination directory
    struct EXT2DirectoryEntry *new_entry = get_directory_entry(dst_req.buf, insert_offset);
    new_entry->inode = src_inode;
    new_entry->name_len = src_name_len;
    new_entry->file_type = EXT2_FT_DIR;
    new_entry->rec_len = new_entry_size;
    
    // Copy nama
    char *new_name_ptr = get_entry_name(new_entry);
    memcpy(new_name_ptr, src_name, src_name_len);
    
    // Update rec_len entry sebelumnya jika perlu
    if (insert_after != NULL) {
        uint16_t actual_size = get_entry_record_len(insert_after->name_len);
        insert_after->rec_len = actual_size;
        
        // Update rec_len entry baru untuk menggunakan sisa ruang
        uint32_t remaining_space = available_space - new_entry_size;
        new_entry->rec_len = new_entry_size + remaining_space;
    }
    
    // 9. Tulis kembali destination directory
    uint32_t dst_bgd = inode_to_bgd(dst_inode);
    uint32_t dst_local = inode_to_local(dst_inode);
    uint32_t dst_itb = bgdtCache.table[dst_bgd].bg_inode_table;
    uint32_t dst_block_index = dst_itb + (dst_local / INODES_PER_TABLE);
    
    struct BlockBuffer dst_inode_buf;
    read_blocks(&dst_inode_buf, dst_block_index, 1);
    struct EXT2Inode *dst_dir_node = &((struct EXT2Inode*)dst_inode_buf.buf)[dst_local % INODES_PER_TABLE];
    
    struct BlockBuffer dst_write_buf = {0};
    memcpy(dst_write_buf.buf, dst_req.buf, BLOCK_SIZE);
    write_blocks(&dst_write_buf, dst_dir_node->i_block[0], 1);
    
    // 10. Hapus entry dari source parent directory
    src_entry->inode = 0;
    
    // Tulis kembali source parent directory
    struct BlockBuffer src_write_buf = {0};
    memcpy(src_write_buf.buf, req.buf, BLOCK_SIZE);
    write_blocks(&src_write_buf, parent_node->i_block[0], 1);
    
    // 11. Update directory counts
    if (src_bgd != dst_bgd) {
        bgdtCache.table[src_bgd].bg_used_dirs_count--;
        bgdtCache.table[dst_bgd].bg_used_dirs_count++;
    }
    
    // 12. Lakukan compaction pada source parent directory
    compact_directory(parent_inode);
    
    // 13. Sync metadata
    sync_metadata();
    
    return true;
}

bool ext2_move_dir_to_parent_of_current_dir(uint32_t current_dir_inode, const char* src, const char* dst){
    (void)current_dir_inode;
    (void)src;
    (void)dst;

        // ✅ QUICK FIX: Manual check dan re-init bgdtCache jika perlu
    if (bgdtCache.table[0].bg_inode_table == 0) {
        // Re-initialize bgdtCache
        struct BlockBuffer buf;
        read_blocks(&buf, 2, 1);
        memcpy(&bgdtCache, buf.buf, sizeof(bgdtCache));
        
        // Jika masih 0, berarti filesystem corrupt atau belum dibuat
        if (bgdtCache.table[0].bg_inode_table == 0) {
            return false;
        }
    }
    
    // Debug: cek nilai parent_inode
    if (current_dir_inode == 0 || current_dir_inode > 1000) {
        return false;
    }
    
    // 1. Validasi parent directory
    uint32_t parent_bgd   = inode_to_bgd(current_dir_inode);
    uint32_t parent_local = inode_to_local(current_dir_inode);
    
    if (parent_bgd >= GROUPS_COUNT) {
        return false;
    }
    
    uint32_t itb = bgdtCache.table[parent_bgd].bg_inode_table;
    if (itb == 0) {
        return false;
    }
    
    uint32_t block_index = itb + (parent_local / INODES_PER_TABLE);
    if (block_index == 0 || block_index > 10000) {
        return false;
    }
    
    struct BlockBuffer buf;
    read_blocks(&buf, block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode*)buf.buf)[parent_local % INODES_PER_TABLE];
    
    if (parent_node->i_mode == 0 || parent_node->i_mode == 0xFFFF) {
        return false;
    }
    
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }
    
    if (parent_node->i_size == 0 || parent_node->i_size > BLOCK_SIZE * 16) {
        return false;
    }
    
    // 2. Cari source directory dalam parent
    struct BlockBuffer bl[2] = {0};
    struct EXT2DriverRequest req = {
        .buf = bl,
        .parent_inode = current_dir_inode,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = 1,
        .name = "."
    };
    
    if (read_directory(&req) != 0) return false;
    
    // uint32_t src_entry_offset = 0;
    struct EXT2DirectoryEntry *src_entry = NULL;
    bool found_src = false;
    
    uint32_t offset = get_dir_first_child_offset(req.buf);
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(req.buf, offset);
        if (entry->rec_len ==  0) break;
        
        if (entry->inode != 0 && 
            entry->name_len == strlen(src) &&
            strncmp(get_entry_name(entry), src, strlen(src)) == 0) {
            src_entry = entry;
            // src_entry_offset = offset;
            found_src = true;
            break;
        }
        offset += entry->rec_len;
    }
    
    if (!found_src) return false;
    
    // Validasi bahwa src adalah direktori
    if (src_entry->file_type != EXT2_FT_DIR) {
        return false;
    }
    // cari inode dari si parent  dari current_dir_inode
    uint32_t parent_inode = 0;
    struct BlockBuffer parent_bl = {0};
    struct EXT2DriverRequest parent_req = {
        .buf          = &parent_bl,
        .name         = "..",
        .name_len     = 2, // ".." has length 2
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    if (read_directory(&parent_req) != 0) {
        // user_syscall(PUTS, (uint32_t)"[mv] READ_DIR error\n", 21, red);
        return false;
    }
    // ambil inode dari direktori parent
    struct EXT2DirectoryEntry *parent_entry = get_directory_entry(&parent_bl, 0);
    if (!parent_entry || parent_entry->inode == 0) {
        // user_syscall(PUTS, (uint32_t)"[mv] parent directory not found\n", 31, red);
        return false;
    }
    parent_inode = parent_entry->inode;
    // write src ke parent_inode
    struct EXT2DriverRequest write_req = {
        .buf = NULL,
        .name = (char *)src,
        .name_len = strlen(src),
        .parent_inode = parent_inode,
        .buffer_size = 0,
        .is_directory = true
    };
    write(&write_req);

    // delete src dari current_dir_inode
    struct EXT2DirectoryEntry *delete_entry = NULL;
    offset = get_dir_first_child_offset(req.buf);
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(req.buf, offset);
        if (entry->rec_len == 0) break;
        
        if (entry->inode != 0 && 
            entry->name_len == strlen(src) &&
            strncmp(get_entry_name(entry), src, strlen(src)) == 0) {
            delete_entry = entry;
            break;
        }
        offset += entry->rec_len;
    }
    if (delete_entry) {
        // Mark entry as deleted
        delete_entry->inode = 0;
        delete_entry->rec_len = 0; // Optional: set rec_len to 0 to indicate deletion
        // Write back the updated directory block
        struct BlockBuffer writeBuf = {0};
        memcpy(writeBuf.buf, req.buf, BLOCK_SIZE);
        write_blocks(&writeBuf, parent_node->i_block[0], 1);
    } else {
        // user_syscall(PUTS, (uint32_t)"[mv] source directory not found in current dir\n", 44, red);
        return false;
    }
    // Update parent pointer di src directory ("..") untuk menunjuk ke parent_inode
    uint32_t src_inode = src_entry->inode;
    uint32_t src_bgd = inode_to_bgd(src_inode);
    uint32_t src_local = inode_to_local(src_inode);
    uint32_t src_itb = bgdtCache.table[src_bgd].bg_inode_table;
    uint32_t src_block_index = src_itb + (src_local / INODES_PER_TABLE);
    struct BlockBuffer src_inode_buf;
    read_blocks(&src_inode_buf, src_block_index, 1);
    struct EXT2Inode *src_dir_node = &((struct EXT2Inode*)src_inode_buf.buf)[src_local % INODES_PER_TABLE];
    // Baca directory block dari src untuk update ".."
    struct BlockBuffer src_dir_buf;
    read_blocks(&src_dir_buf, src_dir_node->i_block[0], 1);
    // Update ".." entry untuk menunjuk ke parent_inode
    struct EXT2DirectoryEntry *dot_entry = (struct EXT2DirectoryEntry *)src_dir_buf.buf;
    struct EXT2DirectoryEntry *dotdot_entry = get_next_directory_entry(dot_entry);
    if (dotdot_entry && dotdot_entry->name_len == 2) {
        dotdot_entry->inode = parent_inode;
        write_blocks(&src_dir_buf, src_dir_node->i_block[0], 1);
    } else {
        // user_syscall(PUTS, (uint32_t)"[mv] '..' entry not found in source directory\n", 44, red);
        return false;
    }
    // 9. Hapus entry dari source parent directory
    src_entry->inode = 0;
    // Tulis kembali source parent directory
    struct BlockBuffer src_write_buf = {0};
    memcpy(src_write_buf.buf, req.buf, BLOCK_SIZE); 
    write_blocks(&src_write_buf, parent_node->i_block[0], 1);
    // 10. Update directory counts
    uint32_t src_bgd2 = inode_to_bgd(src_inode);
    if (src_bgd2 != parent_bgd) {
        bgdtCache.table[src_bgd2].bg_used_dirs_count--;
        bgdtCache.table[parent_bgd].bg_used_dirs_count++;
    }
    // 11. Lakukan compaction pada source parent directory
    compact_directory(current_dir_inode);
    // 12. Sync metadata
    sync_metadata();
    // user_syscall(PUTS, (uint32_t)"[mv] Directory moved successfully\n", 34, green);
    return true;
}
            
bool ext2_move_file_to_parent_of_current_dir(uint32_t current_dir_inode, const char* src, const char* dst){
    (void)dst;
    // ✅ QUICK FIX: Manual check dan re-init bgdtCache jika perlu
    if (bgdtCache.table[0].bg_inode_table == 0) {
        // Re-initialize bgdtCache
        struct BlockBuffer buf;
        read_blocks(&buf, 2, 1);
        memcpy(&bgdtCache, buf.buf, sizeof(bgdtCache));
        
        // Jika masih 0, berarti filesystem corrupt atau belum dibuat
        if (bgdtCache.table[0].bg_inode_table == 0) {
            return false;
        }
    }
    
    // Debug: cek nilai parent_inode
    if (current_dir_inode == 0 || current_dir_inode > 1000) {
        return false;
    }
    
    // 1. Validasi current directory
    uint32_t current_bgd   = inode_to_bgd(current_dir_inode);
    uint32_t current_local = inode_to_local(current_dir_inode);
    
    if (current_bgd >= GROUPS_COUNT) {
        return false;
    }
    
    uint32_t itb = bgdtCache.table[current_bgd].bg_inode_table;
    if (itb == 0) {
        return false;
    }
    
    uint32_t block_index = itb + (current_local / INODES_PER_TABLE);
    if (block_index == 0 || block_index > 10000) {
        return false;
    }
    
    struct BlockBuffer buf;
    read_blocks(&buf, block_index, 1);
    struct EXT2Inode *current_node = &((struct EXT2Inode*)buf.buf)[current_local % INODES_PER_TABLE];
    
    if (current_node->i_mode == 0 || current_node->i_mode == 0xFFFF) {
        return false;
    }
    
    if ((current_node->i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }
    
    if (current_node->i_size == 0 || current_node->i_size > BLOCK_SIZE * 16) {
        return false;
    }
    
    // 2. Baca file dari current directory
    struct BlockBuffer file_buf[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest read_req = {
        .buf           = file_buf,
        .name          = (char*)src,
        .name_len      = strlen(src),
        .parent_inode  = current_dir_inode,
        .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory  = false
    };
    
    if (read(read_req) != 0) {
        return false; // File tidak ditemukan atau tidak bisa dibaca
    }
    
    // 3. Cari parent inode dari current directory
    struct BlockBuffer parent_bl = {0};
    struct EXT2DriverRequest parent_req = {
        .buf          = &parent_bl,
        .name         = "..",
        .name_len     = 2,
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    
    if (read_directory(&parent_req) != 0) {
        return false;
    }
    
    // Ambil inode dari direktori parent
    struct EXT2DirectoryEntry *parent_entry = get_directory_entry(&parent_bl, 0);
    if (!parent_entry || parent_entry->inode == 0) {
        return false;
    }
    uint32_t parent_inode = parent_entry->inode;
    
    // 4. Tulis file ke parent directory
    struct EXT2DriverRequest write_req = {
        .buf           = file_buf,
        .name          = (char*)src,
        .name_len      = strlen(src),
        .parent_inode  = parent_inode,
        .buffer_size   = read_req.buffer_size, // Gunakan ukuran file yang dibaca
        .is_directory  = false
    };
    
    if (write(&write_req) != 0) {
        return false; // Gagal menulis ke parent directory
    }
    
    // 5. Hapus file dari current directory
    struct EXT2DriverRequest delete_req = {
        .buf = NULL,
        .name = (char*)src,
        .name_len = strlen(src),
        .parent_inode = current_dir_inode,
        .buffer_size = 0,
        .is_directory = false
    };
    
    if (delete(delete_req) != 0) {
        // Jika gagal menghapus dari current dir, coba hapus dari parent dir
        // untuk rollback operasi write
        struct EXT2DriverRequest rollback_req = {
            .buf = NULL,
            .name = (char*)src,
            .name_len = strlen(src),
            .parent_inode = parent_inode,
            .buffer_size = 0,
            .is_directory = false
        };
        delete(rollback_req);
        return false;
    }
    
    // 6. Lakukan compaction pada current directory
    compact_directory(current_dir_inode);
    
    // 7. Sync metadata
    sync_metadata();
    
    return true;
}
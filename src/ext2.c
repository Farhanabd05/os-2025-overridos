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

static uint32_t allocate_directory_block(uint32_t preferred_bgd) {
    bool found = false;
    uint32_t dir_block = 0;
    
    for (uint32_t bg = preferred_bgd; bg < GROUPS_COUNT && !found; bg++) {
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
    
    return dir_block;
}

static uint32_t get_fallback_directory_block(uint32_t bgd) {
    uint32_t base_data;
    if (bgd == 0) {
        base_data = 5;
    } else {
        base_data = bgd * BLOCKS_PER_GROUP + 2;
    }
    return base_data + INODES_TABLE_BLOCK_COUNT;
}

static void setup_directory_entry(struct EXT2DirectoryEntry *entry, uint32_t inode, uint8_t name_len, uint16_t rec_len, const char *name) {
    entry->inode = inode;
    entry->name_len = name_len;
    entry->file_type = EXT2_FT_DIR;
    entry->rec_len = rec_len;
    char *entry_name = get_entry_name(entry);
    for (uint8_t i = 0; i < name_len; i++) {
        entry_name[i] = name[i];
    }
}

static void create_directory_entries(struct BlockBuffer *buf, uint32_t inode, uint32_t parent_inode) {
    memset(buf, 0, BLOCK_SIZE);
    
    // Create "." entry
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf->buf;
    uint16_t dot_rec_len = get_entry_record_len(1);
    setup_directory_entry(entry, inode, 1, dot_rec_len, ".");
    
    // Create ".." entry
    struct EXT2DirectoryEntry *entry2 = (struct EXT2DirectoryEntry *)((uint8_t *)buf->buf + entry->rec_len);
    uint16_t dotdot_rec_len = BLOCK_SIZE - entry->rec_len;
    setup_directory_entry(entry2, parent_inode, 2, dotdot_rec_len, "..");
}

void setup_inode_for_directory(struct EXT2Inode *node, uint32_t dir_block) {
    node->i_mode = EXT2_S_IFDIR;
    node->i_size = BLOCK_SIZE;
    node->i_blocks = 1;
    node->i_block[0] = dir_block;
}

void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode) {
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t dir_block = 0;
    
    if (bgdtCache.table[0].bg_block_bitmap != 0) {
        dir_block = allocate_directory_block(bgd);
    }
    
    if (dir_block == 0) {
        dir_block = get_fallback_directory_block(bgd);
    }
    
    setup_inode_for_directory(node, dir_block);

    struct BlockBuffer buf;
    create_directory_entries(&buf, inode, parent_inode);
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

static void write_filesystem_signature(void) {
    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, fs_signature, BLOCK_SIZE);
    write_blocks(&buf, BOOT_SECTOR, 1);
}

static void create_superblock(void) {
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
    
    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, &sb, sizeof(sb));
    write_blocks(&buf, 1, 1);
}

static void create_block_group_descriptor_table(void) {
    struct BlockBuffer buf;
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
}

static void initialize_inode_table(void) {
    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    struct EXT2Inode *inodes = (struct EXT2Inode *)buf.buf;
    init_directory_table(&inodes[0], 1, 1);
    write_blocks(&buf, 5, 1);
    
    memset(&buf, 0, BLOCK_SIZE);
    for (uint32_t blk = 6; blk < 5 + INODES_TABLE_BLOCK_COUNT; blk++) {
        write_blocks(&buf, blk, 1);
    }
}

static void initialize_bitmaps(void) {
    struct BlockBuffer buf;
    
    // Initialize block bitmap for group 0
    memset(&buf, 0, BLOCK_SIZE);
    for (int b = 0; b < 22; b++) {
        ((uint8_t *)buf.buf)[b / 8] |= (1 << (b % 8));
    }
    write_blocks(&buf, 3, 1);
    
    // Initialize inode bitmap for group 0
    memset(&buf, 0, BLOCK_SIZE);
    ((uint8_t *)buf.buf)[0] |= 0x01;
    write_blocks(&buf, 4, 1);

    // Initialize bitmaps for other groups
    for (uint32_t i = 1; i < GROUPS_COUNT; i++) {
        uint32_t base = i * BLOCKS_PER_GROUP;
        
        // Block bitmap
        memset(&buf, 0, BLOCK_SIZE);
        for (int b = 0; b < 18; b++) {
            ((uint8_t *)buf.buf)[b / 8] |= (1 << (b % 8));
        }
        write_blocks(&buf, base + 0, 1);
        
        // Inode bitmap
        memset(&buf, 0, BLOCK_SIZE);
        write_blocks(&buf, base + 1, 1);
    }
}

void create_ext2(void) {
    write_filesystem_signature();
    create_superblock();
    create_block_group_descriptor_table();
    initialize_inode_table();
    initialize_bitmaps();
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

static int8_t validate_read_directory_request(struct EXT2DriverRequest *prequest) {
    if (prequest == NULL) return -1;
    if (prequest->parent_inode == 0) return -1;
    return 0;
}

static int8_t get_parent_inode_info(uint32_t parent_inode, struct EXT2Inode **parent_node, struct BlockBuffer *buf) {
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(buf, parent_block_index, 1);
    *parent_node = &((struct EXT2Inode *)buf->buf)[parent_local % INODES_PER_TABLE];
    
    if (((*parent_node)->i_mode & EXT2_S_IFDIR) == 0) {
        return -1;  // Parent nya bukan folder (jaga jaga aja)
    }
    return 0;
}

static int8_t handle_current_directory_request(struct EXT2DriverRequest *prequest, struct EXT2Inode *parent_node) {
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
    return 1;  // Not a current directory request
}

static int8_t find_directory_entry(struct EXT2DriverRequest *prequest, struct EXT2Inode *parent_node, 
                                   uint32_t *entry_inode, uint32_t *entry_file_type) {
    bool found = false;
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
                    *entry_inode = entry->inode;
                    *entry_file_type = entry->file_type;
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
    if (*entry_file_type != EXT2_FT_DIR) {
        return 1;  // Unchanged: 1 for "Bukan sebuah folder"
    }
    return 0;
}

static int8_t read_target_directory_content(struct EXT2DriverRequest *prequest, uint32_t target_inode) {
    uint32_t target_bgd = inode_to_bgd(target_inode);
    uint32_t target_local = inode_to_local(target_inode);
    uint32_t target_itb = bgdtCache.table[target_bgd].bg_inode_table;
    uint32_t target_block_index = target_itb + (target_local / INODES_PER_TABLE);
    struct BlockBuffer buf;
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

int8_t read_directory(struct EXT2DriverRequest *prequest) {
    // Validate request
    int8_t validation_result = validate_read_directory_request(prequest);
    if (validation_result != 0) return validation_result;
    
    // Get parent inode information
    struct EXT2Inode *parent_node;
    struct BlockBuffer buf;
    int8_t parent_result = get_parent_inode_info(prequest->parent_inode, &parent_node, &buf);
    if (parent_result != 0) return parent_result;
    
    // Handle current directory request (".")
    int8_t current_dir_result = handle_current_directory_request(prequest, parent_node);
    if (current_dir_result == 0) return 0;  // Successfully handled current directory
    if (current_dir_result == -1) return -1;  // Error occurred
    
    // Find directory entry
    uint32_t entry_inode = 0;
    uint32_t entry_file_type = 0;
    int8_t find_result = find_directory_entry(prequest, parent_node, &entry_inode, &entry_file_type);
    if (find_result != 0) return find_result;
    
    // Read target directory content
    return read_target_directory_content(prequest, entry_inode);
}

static int8_t validate_read_request(struct EXT2DriverRequest request) {
    if (request.parent_inode == 0) {
        return -1; // Parent inode nya ga valid karena ga mungkin 0
    }
    return 0;
}

static int8_t get_parent_node_for_read(uint32_t parent_inode, struct EXT2Inode **parent_node, struct BlockBuffer *buf) {
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(buf, parent_block_index, 1);
    *parent_node = &((struct EXT2Inode *)buf->buf)[parent_local % INODES_PER_TABLE];
    
    if (((*parent_node)->i_mode & EXT2_S_IFDIR) == 0) {
        return -1; // Parentnya bukan folder
    }
    return 0;
}

static int8_t find_file_entry(struct EXT2DriverRequest request, struct EXT2Inode *parent_node, 
                             uint32_t *entry_inode, uint32_t *entry_file_type) {
    bool found = false;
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
                    *entry_inode = entry->inode;
                    *entry_file_type = entry->file_type;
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
    
    if (*entry_file_type != EXT2_FT_REG_FILE) {
        return 1; // Bukan File rek
    }
    
    return 0;
}

static int8_t get_file_node(uint32_t file_inode, struct EXT2Inode **file_node, struct BlockBuffer *buf) {
    uint32_t file_bgd = inode_to_bgd(file_inode);
    uint32_t file_local = inode_to_local(file_inode);
    uint32_t file_itb = bgdtCache.table[file_bgd].bg_inode_table;
    uint32_t file_block_index = file_itb + (file_local / INODES_PER_TABLE);
    read_blocks(buf, file_block_index, 1);
    *file_node = &((struct EXT2Inode *)buf->buf)[file_local % INODES_PER_TABLE];
    return 0;
}

static int8_t validate_buffer_size(struct EXT2DriverRequest request, uint32_t file_size) {
    if (request.buffer_size < file_size) {
        return -1; // Buffer size too small for file content
    }
    return 0;
}

static void read_direct_blocks(struct EXT2Inode *file_node, struct EXT2DriverRequest request, 
                              uint32_t *to_read, uint32_t *copied) {
    // Copy direct blocks
    for (uint32_t i = 0; i < 12 && *to_read > 0; i++) {
        uint32_t block_id = file_node->i_block[i];
        if (block_id == 0) continue;
        struct BlockBuffer dataBuf;
        read_blocks(&dataBuf, block_id, 1);
        uint32_t copy_len = (*to_read > BLOCK_SIZE) ? BLOCK_SIZE : *to_read;
        memcpy((uint8_t *)request.buf + *copied, dataBuf.buf, copy_len);
        *copied += copy_len;
        *to_read -= copy_len;
    }
}

static void read_single_indirect_blocks(struct EXT2Inode *file_node, struct EXT2DriverRequest request,
                                       uint32_t *to_read, uint32_t *copied) {
    // Handle single indirect blocks
    if (*to_read > 0 && file_node->i_block[12] != 0) {
        struct BlockBuffer indBuf;
        read_blocks(&indBuf, file_node->i_block[12], 1);
        uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
        for (uint32_t j = 0; j < BLOCK_SIZE/4 && *to_read > 0; j++) {
            uint32_t block_id = ind_ptrs[j];
            if (block_id == 0) continue;
            struct BlockBuffer dataBuf;
            read_blocks(&dataBuf, block_id, 1);
            uint32_t copy_len = (*to_read > BLOCK_SIZE) ? BLOCK_SIZE : *to_read;
            memcpy((uint8_t *)request.buf + *copied, dataBuf.buf, copy_len);
            *copied += copy_len;
            *to_read -= copy_len;
        }
    }
}

static void read_double_indirect_blocks(struct EXT2Inode *file_node, struct EXT2DriverRequest request,
                                       uint32_t *to_read, uint32_t *copied) {
    // Handle double indirect blocks
    if (*to_read > 0 && file_node->i_block[13] != 0) {
        struct BlockBuffer dblBuf;
        read_blocks(&dblBuf, file_node->i_block[13], 1);
        uint32_t *dbl_ptrs = (uint32_t *)dblBuf.buf;
        for (uint32_t k = 0; k < BLOCK_SIZE/4 && *to_read > 0; k++) {
            uint32_t ind_block = dbl_ptrs[k];
            if (ind_block == 0) break;
            struct BlockBuffer indBuf;
            read_blocks(&indBuf, ind_block, 1);
            uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
            for (uint32_t l = 0; l < BLOCK_SIZE/4 && *to_read > 0; l++) {
                uint32_t block_id = ind_ptrs[l];
                if (block_id == 0) continue;
                struct BlockBuffer dataBuf;
                read_blocks(&dataBuf, block_id, 1);
                uint32_t copy_len = (*to_read > BLOCK_SIZE) ? BLOCK_SIZE : *to_read;
                memcpy((uint8_t *)request.buf + *copied, dataBuf.buf, copy_len);
                *copied += copy_len;
                *to_read -= copy_len;
            }
        }
    }
}

int8_t read(struct EXT2DriverRequest request) {
    // Validate request
    int8_t validation_result = validate_read_request(request);
    if (validation_result != 0) return validation_result;
    
    // Get parent node
    struct EXT2Inode *parent_node;
    struct BlockBuffer buf;
    int8_t parent_result = get_parent_node_for_read(request.parent_inode, &parent_node, &buf);
    if (parent_result != 0) return parent_result;
    
    // Find file entry
    uint32_t entry_inode = 0;
    uint32_t entry_file_type = 0;
    int8_t find_result = find_file_entry(request, parent_node, &entry_inode, &entry_file_type);
    if (find_result != 0) return find_result;
    
    // Get file node
    struct EXT2Inode *file_node;
    int8_t file_node_result = get_file_node(entry_inode, &file_node, &buf);
    if (file_node_result != 0) return file_node_result;
    
    uint32_t file_size = file_node->i_size;
    
    // Validate buffer size
    int8_t buffer_result = validate_buffer_size(request, file_size);
    if (buffer_result != 0) return buffer_result;
    
    uint32_t to_read = file_size;
    uint32_t copied = 0;
    
    // Read file content from different block types
    read_direct_blocks(file_node, request, &to_read, &copied);
    read_single_indirect_blocks(file_node, request, &to_read, &copied);
    read_double_indirect_blocks(file_node, request, &to_read, &copied);
    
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

static void deallocate_directory_count(uint32_t bg) {
    if (bgdtCache.table[bg].bg_used_dirs_count > 0) {
        bgdtCache.table[bg].bg_used_dirs_count--;
    }
}

static void deallocate_single_block(uint32_t block_id) {
    if (block_id == 0) return;
    
    uint32_t grp = block_id / BLOCKS_PER_GROUP;
    uint32_t off = block_id % BLOCKS_PER_GROUP;
    struct BlockBuffer bmp;
    read_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
    bmp.buf[off/8] &= ~(1 << (off % 8));
    write_blocks(&bmp, bgdtCache.table[grp].bg_block_bitmap, 1);
    bgdtCache.table[grp].bg_free_blocks_count++;
    superBlock.s_free_blocks_count++;
}

static void deallocate_direct_blocks(struct EXT2Inode *node, uint32_t *remain) {
    for (uint32_t i = 0; i < 12 && *remain > 0; i++) {
        deallocate_single_block(node->i_block[i]);
        (*remain)--;
    }
}

static void deallocate_single_indirect_block(uint32_t indirect_block, uint32_t *remain) {
    if (*remain <= 0 || indirect_block == 0) return;
    
    struct BlockBuffer indBuf;
    read_blocks(&indBuf, indirect_block, 1);
    uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
    uint32_t count = (*remain < BLOCK_SIZE/4) ? *remain : (BLOCK_SIZE/4);
    
    for (uint32_t j = 0; j < count; j++) {
        deallocate_single_block(ind_ptrs[j]);
    }
    
    deallocate_single_block(indirect_block);
    *remain = (*remain > count) ? (*remain - count) : 0;
}

static void deallocate_double_indirect_block(uint32_t double_indirect_block, uint32_t remain) {
    if (remain <= 0 || double_indirect_block == 0) return;
    
    struct BlockBuffer dblBuf;
    read_blocks(&dblBuf, double_indirect_block, 1);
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
                deallocate_single_block(ind_ptrs[l]);
            }
            
            deallocate_single_block(ind_block);
            total -= cnt;
        }
    }
    
    deallocate_single_block(double_indirect_block);
}

static void clear_inode_from_table(uint32_t inode, struct BlockBuffer *buf) {
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t inode_block_index = bgdtCache.table[bg].bg_inode_table + (local / INODES_PER_TABLE);
    
    memset(&((struct EXT2Inode *)buf->buf)[local % INODES_PER_TABLE], 0, sizeof(struct EXT2Inode));
    write_blocks(buf, inode_block_index, 1);
}

static void free_inode_bitmap(uint32_t inode) {
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    
    struct BlockBuffer bmp;
    read_blocks(&bmp, bgdtCache.table[bg].bg_inode_bitmap, 1);
    uint32_t idx = local;
    bmp.buf[idx/8] &= ~(1 << (idx % 8));
    write_blocks(&bmp, bgdtCache.table[bg].bg_inode_bitmap, 1);
    bgdtCache.table[bg].bg_free_inodes_count++;
    superBlock.s_free_inodes_count++;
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
        deallocate_directory_count(bg);
    }
    
    uint32_t remain = node->i_blocks;
    
    deallocate_direct_blocks(node, &remain);
    deallocate_single_indirect_block(node->i_block[12], &remain);
    deallocate_double_indirect_block(node->i_block[13], remain);
    
    clear_inode_from_table(inode, &buf);
    free_inode_bitmap(inode);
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

uint32_t deallocate_block(uint32_t *block_locations, uint32_t num_blocks, struct BlockBuffer *bitmap_buffer, uint32_t indirection_depth, uint32_t *current_bgd, bool is_bgd_loaded) {
    if (block_locations == NULL || num_blocks == 0) {
        return *current_bgd;
    }

    struct BlockBuffer temp_buffer;
    uint32_t pointers_per_block = BLOCK_SIZE / sizeof(uint32_t);
    
    if (indirection_depth == 0) {
        for (uint32_t block_index = 0; block_index < num_blocks; block_index++) {
            if (block_locations[block_index] == 0) continue;
            
            uint32_t target_block_id = block_locations[block_index];
            uint32_t block_group = target_block_id / BLOCKS_PER_GROUP;
            uint32_t block_offset = target_block_id % BLOCKS_PER_GROUP;
            
            if (!bitmap_buffer || block_group != *current_bgd) {
                if (bitmap_buffer) {
                    write_blocks(bitmap_buffer, bgdtCache.table[*current_bgd].bg_block_bitmap, 1);
                }
                *current_bgd = block_group;
                read_blocks(&temp_buffer, bgdtCache.table[block_group].bg_block_bitmap, 1);
                bitmap_buffer = &temp_buffer;
            }
            
            bitmap_buffer->buf[block_offset/8] &= ~(1 << (block_offset % 8));
            
            bgdtCache.table[block_group].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
            
            block_locations[block_index] = 0;
        }
    } else if (indirection_depth == 1) {
        for (uint32_t block_index = 0; block_index < num_blocks && block_locations[block_index] != 0; block_index++) {
            read_blocks(&temp_buffer, block_locations[block_index], 1);
            uint32_t *indirect_pointers = (uint32_t *)temp_buffer.buf;
            
            uint32_t blocks_to_process = (num_blocks > pointers_per_block) ? pointers_per_block : num_blocks;
            deallocate_block(indirect_pointers, blocks_to_process, bitmap_buffer, 0, current_bgd, is_bgd_loaded);
            
            uint32_t target_block_id = block_locations[block_index];
            uint32_t block_group = target_block_id / BLOCKS_PER_GROUP;
            uint32_t block_offset = target_block_id % BLOCKS_PER_GROUP;
            
            if (!bitmap_buffer || block_group != *current_bgd) {
                if (bitmap_buffer) {
                    write_blocks(bitmap_buffer, bgdtCache.table[*current_bgd].bg_block_bitmap, 1);
                }
                *current_bgd = block_group;
                read_blocks(&temp_buffer, bgdtCache.table[block_group].bg_block_bitmap, 1);
                bitmap_buffer = &temp_buffer;
            }
            
            bitmap_buffer->buf[block_offset/8] &= ~(1 << (block_offset % 8));
            
            bgdtCache.table[block_group].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
            
            block_locations[block_index] = 0;
        }
    } else if (indirection_depth == 2) {
        for (uint32_t block_index = 0; block_index < num_blocks && block_locations[block_index] != 0; block_index++) {
            read_blocks(&temp_buffer, block_locations[block_index], 1);
            uint32_t *double_indirect_pointers = (uint32_t *)temp_buffer.buf;
            
            for (uint32_t pointer_index = 0; pointer_index < pointers_per_block && double_indirect_pointers[pointer_index] != 0; pointer_index++) {
                uint32_t remaining_blocks = (num_blocks > (pointer_index+1)*pointers_per_block) ? pointers_per_block : (num_blocks - pointer_index*pointers_per_block);
                if (remaining_blocks == 0) break;
                
                deallocate_block(&double_indirect_pointers[pointer_index], 1, bitmap_buffer, 1, current_bgd, is_bgd_loaded);
            }
            
            uint32_t target_block_id = block_locations[block_index];
            uint32_t block_group = target_block_id / BLOCKS_PER_GROUP;
            uint32_t block_offset = target_block_id % BLOCKS_PER_GROUP;
            
            if (!bitmap_buffer || block_group != *current_bgd) {
                if (bitmap_buffer) {
                    write_blocks(bitmap_buffer, bgdtCache.table[*current_bgd].bg_block_bitmap, 1);
                }
                *current_bgd = block_group;
                read_blocks(&temp_buffer, bgdtCache.table[block_group].bg_block_bitmap, 1);
                bitmap_buffer = &temp_buffer;
            }
            
            bitmap_buffer->buf[block_offset/8] &= ~(1 << (block_offset % 8));
            
            bgdtCache.table[block_group].bg_free_blocks_count++;
            superBlock.s_free_blocks_count++;
            
            block_locations[block_index] = 0;
        }
    }
    
    if (bitmap_buffer) {
        write_blocks(bitmap_buffer, bgdtCache.table[*current_bgd].bg_block_bitmap, 1);
    }
    
    return *current_bgd;
}

static uint32_t allocate_single_block(uint32_t preferred_bgd) {
    for (uint32_t bg = preferred_bgd; bg < GROUPS_COUNT; bg++) {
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
                            return bg * BLOCKS_PER_GROUP + bit_idx;
                        }
                    }
                }
            }
        }
    }
    return 0;
}

static void write_data_block(uint32_t block_num, uint8_t *data, uint32_t allocated, uint32_t blocks_needed, uint32_t file_size) {
    struct BlockBuffer dataBuf;
    memset(&dataBuf, 0, BLOCK_SIZE);
    uint32_t to_copy = (allocated == blocks_needed - 1) ? (file_size % BLOCK_SIZE) : BLOCK_SIZE;
    if (to_copy == 0) to_copy = BLOCK_SIZE;
    memcpy(dataBuf.buf, data + allocated * BLOCK_SIZE, to_copy);
    write_blocks(&dataBuf, block_num, 1);
}

static void allocate_direct_blocks(uint8_t *data, struct EXT2Inode *node, uint32_t preferred_bgd, uint32_t *allocated) {
    uint32_t blocks_needed = node->i_blocks;
    for (uint32_t i = 0; i < 12 && *allocated < blocks_needed; i++) {
        uint32_t block_num = allocate_single_block(preferred_bgd);
        if (block_num == 0) break;
        
        node->i_block[i] = block_num;
        write_data_block(block_num, data, *allocated, blocks_needed, node->i_size);
        (*allocated)++;
    }
}

static bool need_single_indirect_blocks(uint32_t allocated, uint32_t blocks_needed) {
    return allocated < blocks_needed;
}

static uint32_t allocate_single_indirect_pointer_block(uint32_t preferred_bgd, struct EXT2Inode *node) {
    uint32_t pointer_block = allocate_single_block(preferred_bgd);
    if (pointer_block != 0) {
        node->i_block[12] = pointer_block;
    }
    return pointer_block;
}

static bool has_single_indirect_block(uint32_t pointer_block) {
    return pointer_block != 0;
}

static void allocate_single_indirect_blocks(uint8_t *data, struct EXT2Inode *node, uint32_t preferred_bgd, uint32_t *allocated) {
    uint32_t blocks_needed = node->i_blocks;
    uint32_t pointer_block = allocate_single_indirect_pointer_block(preferred_bgd, node);
    
    if (has_single_indirect_block(pointer_block)) {
        struct BlockBuffer ptrBuf;
        memset(&ptrBuf, 0, BLOCK_SIZE);
        uint32_t ptr_idx = 0;
        
        while (*allocated < blocks_needed && ptr_idx < BLOCK_SIZE/4) {
            uint32_t block_num = allocate_single_block(preferred_bgd);
            if (block_num == 0) break;
            
            ptrBuf.buf[ptr_idx*4] = (uint8_t)(block_num & 0xFF);
            ptrBuf.buf[ptr_idx*4 + 1] = (uint8_t)((block_num >> 8) & 0xFF);
            ptrBuf.buf[ptr_idx*4 + 2] = (uint8_t)((block_num >> 16) & 0xFF);
            ptrBuf.buf[ptr_idx*4 + 3] = (uint8_t)((block_num >> 24) & 0xFF);
            
            write_data_block(block_num, data, *allocated, blocks_needed, node->i_size);
            (*allocated)++;
            ptr_idx++;
        }
        write_blocks(&ptrBuf, pointer_block, 1);
    }
}

static bool need_double_indirect_blocks(uint32_t allocated, uint32_t blocks_needed) {
    return allocated < blocks_needed;
}

static uint32_t allocate_double_indirect_pointer_block(uint32_t preferred_bgd, struct EXT2Inode *node) {
    uint32_t dbl_block = allocate_single_block(preferred_bgd);
    if (dbl_block != 0) {
        node->i_block[13] = dbl_block;
    }
    return dbl_block;
}

static bool has_double_indirect_block(uint32_t dbl_block) {
    return dbl_block != 0;
}

static void allocate_double_indirect_blocks(uint8_t *data, struct EXT2Inode *node, uint32_t preferred_bgd, uint32_t *allocated) {
    uint32_t blocks_needed = node->i_blocks;
    uint32_t dbl_block = allocate_double_indirect_pointer_block(preferred_bgd, node);
    
    if (has_double_indirect_block(dbl_block)) {
        struct BlockBuffer dblBuf;
        memset(&dblBuf, 0, BLOCK_SIZE);
        uint32_t dbl_idx = 0;
        
        while (*allocated < blocks_needed && dbl_idx < BLOCK_SIZE/4) {
            uint32_t ind_block = allocate_single_block(preferred_bgd);
            if (ind_block == 0) break;
            
            dblBuf.buf[dbl_idx*4] = (uint8_t)(ind_block & 0xFF);
            dblBuf.buf[dbl_idx*4 + 1] = (uint8_t)((ind_block >> 8) & 0xFF);
            dblBuf.buf[dbl_idx*4 + 2] = (uint8_t)((ind_block >> 16) & 0xFF);
            dblBuf.buf[dbl_idx*4 + 3] = (uint8_t)((ind_block >> 24) & 0xFF);
            
            struct BlockBuffer ptrBuf;
            memset(&ptrBuf, 0, BLOCK_SIZE);
            uint32_t ptr_idx = 0;
            
            while (*allocated < blocks_needed && ptr_idx < BLOCK_SIZE/4) {
                uint32_t block_num = allocate_single_block(preferred_bgd);
                if (block_num == 0) break;
                
                ptrBuf.buf[ptr_idx*4] = (uint8_t)(block_num & 0xFF);
                ptrBuf.buf[ptr_idx*4 + 1] = (uint8_t)((block_num >> 8) & 0xFF);
                ptrBuf.buf[ptr_idx*4 + 2] = (uint8_t)((block_num >> 16) & 0xFF);
                ptrBuf.buf[ptr_idx*4 + 3] = (uint8_t)((block_num >> 24) & 0xFF);
                
                write_data_block(block_num, data, *allocated, blocks_needed, node->i_size);
                (*allocated)++;
                ptr_idx++;
            }
            write_blocks(&ptrBuf, ind_block, 1);
            dbl_idx++;
        }
        write_blocks(&dblBuf, dbl_block, 1);
    }
}

void allocate_node_blocks(void *ptr, struct EXT2Inode *node, uint32_t prefered_bgd) {
    uint8_t *data = (uint8_t *)ptr;
    uint32_t allocated = 0;
    
    allocate_direct_blocks(data, node, prefered_bgd, &allocated);
    
    if (need_single_indirect_blocks(allocated, node->i_blocks)) {
        allocate_single_indirect_blocks(data, node, prefered_bgd, &allocated);
    }
    
    if (need_double_indirect_blocks(allocated, node->i_blocks)) {
        allocate_double_indirect_blocks(data, node, prefered_bgd, &allocated);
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
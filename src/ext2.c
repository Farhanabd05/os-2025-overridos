#include "header/filesystem/ext2.h"
#include <stdint.h>

const uint8_t fs_signature[BLOCK_SIZE] = {
    'C', 'o', 'u', 'r', 's', 'e', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
    'D', 'e', 's', 'i', 'g', 'n', 'e', 'd', ' ', 'b', 'y', ' ', ' ', ' ', ' ', ' ',
    'L', 'a', 'b', ' ', 'S', 'i', 's', 't', 'e', 'r', ' ', 'I', 'T', 'B', ' ', ' ',
    'M', 'a', 'd', 'e', ' ', 'w', 'i', 't', 'h', ' ', '<', '3', ' ', ' ', ' ', ' ',
    '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '2', '0', '2', '5', '\n',
    [BLOCK_SIZE-2] = 'O',
    [BLOCK_SIZE-1] = 'k',
};

static struct EXT2Superblock superBlock;
static struct EXT2BlockGroupDescriptorTable bgdtCache;

/* Helper Functions */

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
    uint16_t size = 8 + name_len;
    uint16_t rec_len = (size + 3) & ~3;
    return rec_len == 0 ? BLOCK_SIZE : rec_len;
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

/* Get an inode structure from its number */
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

/* Write an inode structure back to disk */
void sync_node(struct EXT2Inode *node, uint32_t inode) {
    if (inode == 0 || node == NULL) return;
    
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t itb = bgdtCache.table[bgd].bg_inode_table;
    uint32_t block_index = itb + (local / INODES_PER_TABLE);
    
    struct BlockBuffer buf;
    read_blocks(&buf, block_index, 1);
    ((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE] = *node;
    write_blocks(&buf, block_index, 1);
}

/* Sync metadata to disk */
static void sync_metadata() {
    struct BlockBuffer buf;
    memcpy(buf.buf, &superBlock, sizeof(superBlock));
    write_blocks(&buf, 1, 1);
    memcpy(buf.buf, &bgdtCache, sizeof(bgdtCache));
    write_blocks(&buf, 2, 1);
}

/* Find a directory entry by name in a directory */
bool find_entry_in_dir(uint32_t dir_inode, const char *name, uint32_t name_len, 
                      uint32_t *out_inode, uint32_t *out_file_type) {
    if (dir_inode == 0 || name == NULL) return false;
    
    struct BlockBuffer buf;
    struct EXT2Inode dir_node;
    
    if (!get_inode(dir_inode, &dir_node, &buf)) {
        return false;
    }
    
    if ((dir_node.i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }
    
    bool found = false;
    uint32_t blocks = dir_node.i_blocks;
    
    for (uint32_t bi = 0; bi < blocks && !found; bi++) {
        uint32_t block_id = dir_node.i_block[bi];
        if (block_id == 0) break;
        
        struct BlockBuffer dirBuf;
        read_blocks(&dirBuf, block_id, 1);
        uint32_t offset = 0;
        
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(dirBuf.buf, offset);
            
            if (entry->inode != 0 && 
                entry->name_len == name_len &&
                memcmp(get_entry_name(entry), name, name_len) == 0) {
                
                if (out_inode) *out_inode = entry->inode;
                if (out_file_type) *out_file_type = entry->file_type;
                found = true;
                break;
            }
            
            if (entry->rec_len == 0) break;
            offset += entry->rec_len;
        }
    }
    
    return found;
}

/* Initialize a directory with "." and ".." entries */
void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode) {
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t base_data = (bgd == 0) ? 5 : (bgd * BLOCKS_PER_GROUP + 2);
    uint32_t dir_block = base_data + INODES_TABLE_BLOCK_COUNT;
    
    // Setup inode metadata
    node->i_mode = EXT2_S_IFDIR;
    node->i_size = BLOCK_SIZE;
    node->i_blocks = 1;
    node->i_block[0] = dir_block;
    
    // Create directory entries
    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    
    // "." entry
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf.buf;
    entry->inode = inode;
    entry->name_len = 1;
    entry->file_type = EXT2_FT_DIR;
    entry->rec_len = get_entry_record_len(1);
    char *name = get_entry_name(entry);
    name[0] = '.';
    
    // ".." entry
    struct EXT2DirectoryEntry *entry2 = get_next_directory_entry(entry);
    entry2->inode = parent_inode;
    entry2->name_len = 2;
    entry2->file_type = EXT2_FT_DIR;
    entry2->rec_len = BLOCK_SIZE - entry->rec_len;
    char *name2 = get_entry_name(entry2);
    name2[0] = '.';
    name2[1] = '.';
    
    write_blocks(&buf, dir_block, 1);
}

/* Filesystem Creation and Initialization */

bool is_empty_storage(void) {
    struct BlockBuffer buf;
    read_blocks(&buf, BOOT_SECTOR, 1);
    uint16_t sig = *(uint16_t *)buf.buf;
    return (sig != *(uint16_t *)fs_signature);
}

void create_ext2(void) {
    // Create boot sector with signature
    struct BlockBuffer buf;
    memset(&buf, 0, BLOCK_SIZE);
    memcpy(buf.buf, fs_signature, BLOCK_SIZE);
    write_blocks(&buf, BOOT_SECTOR, 1);

    // Initialize superblock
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

    // Initialize block group descriptor table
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

    // Create root directory
    memset(&buf, 0, BLOCK_SIZE);
    struct EXT2Inode *inodes = (struct EXT2Inode *)buf.buf;
    init_directory_table(&inodes[0], 1, 1);
    write_blocks(&buf, 5, 1);
    
    // Initialize rest of inode table blocks
    memset(&buf, 0, BLOCK_SIZE);
    for (uint32_t blk = 6; blk < 5 + INODES_TABLE_BLOCK_COUNT; blk++) {
        write_blocks(&buf, blk, 1);
    }

    // Set up block bitmap for first block group
    memset(&buf, 0, BLOCK_SIZE);
    for (int b = 0; b < 22; b++) {
        ((uint8_t *)buf.buf)[b / 8] |= (1 << (b % 8));
    }
    write_blocks(&buf, 3, 1);
    
    // Set up inode bitmap for first block group
    memset(&buf, 0, BLOCK_SIZE);
    ((uint8_t *)buf.buf)[0] |= 0x01;
    write_blocks(&buf, 4, 1);

    // Initialize bitmaps for other block groups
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

void initialize_filesystem_ext2(void) {
    if (is_empty_storage()) {
        create_ext2();
    }
    
    // Load superblock and block group descriptor table from disk
    struct BlockBuffer buf;
    read_blocks(&buf, 1, 1);
    memcpy(&superBlock, buf.buf, sizeof(superBlock));

    read_blocks(&buf, 2, 1);
    memcpy(&bgdtCache, buf.buf, sizeof(bgdtCache));
}

/* Directory Operations */

bool is_directory_empty(uint32_t inode) {
    struct BlockBuffer buf;
    struct EXT2Inode node;
    
    if (!get_inode(inode, &node, &buf)) {
        return false;
    }
    
    if ((node.i_mode & EXT2_S_IFDIR) == 0) {
        return false;
    }

    uint32_t dir_block = node.i_block[0];
    read_blocks(&buf, dir_block, 1);
    
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf.buf;
    entry = get_next_directory_entry(entry);  // Skip "."
    if (!entry) return true;
    
    entry = get_next_directory_entry(entry);  // Skip ".."
    if (!entry) return true;
    
    return (entry->inode == 0);
}

int8_t read_directory(struct EXT2DriverRequest *request) {
    if (request == NULL) return -1;
    
    uint32_t parent_inode = request->parent_inode;
    if (parent_inode == 0) {
        return 3;
    }
    
    // Find the directory entry
    uint32_t entry_inode = 0;
    uint32_t entry_file_type = 0;
    
    if (!find_entry_in_dir(parent_inode, request->name, request->name_len, 
                          &entry_inode, &entry_file_type)) {
        return 2;
    }
    
    if (entry_file_type != EXT2_FT_DIR) {
        return 1;
    }
    
    // Get the target directory's inode
    struct BlockBuffer buf;
    struct EXT2Inode target_node;
    
    if (!get_inode(entry_inode, &target_node, &buf)) {
        return 3;
    }
    
    if (target_node.i_blocks == 0) {
        return 3;
    }
    
    uint32_t dir_block = target_node.i_block[0];
    if (dir_block == 0) {
        return 3;
    }
    
    // Read the directory data
    struct BlockBuffer dataBuf;
    read_blocks(&dataBuf, dir_block, 1);
    
    // Check buffer size
    if (request->buffer_size < target_node.i_size) {
        return 4;  // Buffer too small
    }
    
    // Copy directory data to provided buffer
    memcpy(request->buf, dataBuf.buf, target_node.i_size);
    return 0;
}

// CRUD
int8_t read(struct EXT2DriverRequest request) {
    // Validate parent inode
    if (request.parent_inode == 0) {
        return 4;
    }
    
    // Get the parent directory's inode
    struct BlockBuffer buf;
    struct EXT2Inode parent_node;
    
    if (!get_inode(request.parent_inode, &parent_node, &buf)) {
        return 4;
    }
    
    // Verify parent is a directory
    if ((parent_node.i_mode & EXT2_S_IFDIR) == 0) {
        return 4;
    }
    
    // Find the file entry by name in parent directory
    uint32_t entry_inode = 0;
    uint32_t entry_file_type = 0;
    
    if (!find_entry_in_dir(request.parent_inode, request.name, request.name_len, 
                          &entry_inode, &entry_file_type)) {
        return 3; // Entry not found
    }
    
    // Verify it's a regular file
    if (entry_file_type != EXT2_FT_REG_FILE) {
        return 1; // Not a regular file
    }
    
    // Get the file's inode
    struct EXT2Inode file_node;
    
    if (!get_inode(entry_inode, &file_node, &buf)) {
        return 4;
    }
    
    // Check if buffer is large enough
    uint32_t file_size = file_node.i_size;
    if (request.buffer_size < file_size) {
        return 2; // Buffer too small
    }
    
    // Read file data blocks
    uint32_t bytes_remaining = file_size;
    uint32_t bytes_copied = 0;
    
    // Read direct blocks
    for (uint32_t i = 0; i < 12 && bytes_remaining > 0; i++) {
        uint32_t block_id = file_node.i_block[i];
        if (block_id == 0) break;
        
        struct BlockBuffer data_buf;
        read_blocks(&data_buf, block_id, 1);
        
        uint32_t copy_len = (bytes_remaining > BLOCK_SIZE) ? BLOCK_SIZE : bytes_remaining;
        memcpy((uint8_t *)request.buf + bytes_copied, data_buf.buf, copy_len);
        
        bytes_copied += copy_len;
        bytes_remaining -= copy_len;
    }
    
    // Read singly indirect blocks if needed
    if (bytes_remaining > 0 && file_node.i_block[12] != 0) {
        struct BlockBuffer indirect_buf;
        read_blocks(&indirect_buf, file_node.i_block[12], 1);
        uint32_t *indirect_ptrs = (uint32_t *)indirect_buf.buf;
        
        for (uint32_t j = 0; j < BLOCK_SIZE/4 && bytes_remaining > 0; j++) {
            uint32_t block_id = indirect_ptrs[j];
            if (block_id == 0) break;
            
            struct BlockBuffer data_buf;
            read_blocks(&data_buf, block_id, 1);
            
            uint32_t copy_len = (bytes_remaining > BLOCK_SIZE) ? BLOCK_SIZE : bytes_remaining;
            memcpy((uint8_t *)request.buf + bytes_copied, data_buf.buf, copy_len);
            
            bytes_copied += copy_len;
            bytes_remaining -= copy_len;
        }
    }
    
    // Read doubly indirect blocks if needed
    if (bytes_remaining > 0 && file_node.i_block[13] != 0) {
        struct BlockBuffer doubly_buf;
        read_blocks(&doubly_buf, file_node.i_block[13], 1);
        uint32_t *doubly_ptrs = (uint32_t *)doubly_buf.buf;
        
        for (uint32_t k = 0; k < BLOCK_SIZE/4 && bytes_remaining > 0; k++) {
            uint32_t indirect_block = doubly_ptrs[k];
            if (indirect_block == 0) break;
            
            struct BlockBuffer indirect_buf;
            read_blocks(&indirect_buf, indirect_block, 1);
            uint32_t *indirect_ptrs = (uint32_t *)indirect_buf.buf;
            
            for (uint32_t l = 0; l < BLOCK_SIZE/4 && bytes_remaining > 0; l++) {
                uint32_t block_id = indirect_ptrs[l];
                if (block_id == 0) break;
                
                struct BlockBuffer data_buf;
                read_blocks(&data_buf, block_id, 1);
                
                uint32_t copy_len = (bytes_remaining > BLOCK_SIZE) ? BLOCK_SIZE : bytes_remaining;
                memcpy((uint8_t *)request.buf + bytes_copied, data_buf.buf, copy_len);
                
                bytes_copied += copy_len;
                bytes_remaining -= copy_len;
            }
        }
    }
    
    return 0; // Success
}

int8_t write(struct EXT2DriverRequest *request) {
    if (request == NULL) return -1;
    uint32_t parent_inode = request->parent_inode;
    if (parent_inode == 0) {
        return 2;
    }
    uint32_t parent_bgd = inode_to_bgd(parent_inode);
    uint32_t parent_local = inode_to_local(parent_inode);
    struct BlockBuffer buf;
    uint32_t parent_itb = bgdtCache.table[parent_bgd].bg_inode_table;
    uint32_t parent_block_index = parent_itb + (parent_local / INODES_PER_TABLE);
    read_blocks(&buf, parent_block_index, 1);
    struct EXT2Inode *parent_node = &((struct EXT2Inode *)buf.buf)[parent_local % INODES_PER_TABLE];
    if ((parent_node->i_mode & EXT2_S_IFDIR) == 0) {
        return 2;
    }
    uint32_t blocks = parent_node->i_blocks;
    for (uint32_t bi = 0; bi < blocks; bi++) {
        uint32_t block_id = parent_node->i_block[bi];
        if (block_id == 0) continue;
        struct BlockBuffer dirBuf;
        read_blocks(&dirBuf, block_id, 1);
        uint32_t offset = 0;
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)((uint8_t *)dirBuf.buf + offset);
            if (entry->inode != 0) {
                uint16_t name_len = entry->name_len;
                if (name_len == request->name_len &&
                    memcmp(get_entry_name(entry), request->name, name_len) == 0) {
                    return 1;
                }
            }
            if (entry->rec_len == 0) break;
            offset += entry->rec_len;
        }
    }
    uint32_t new_inode = allocate_node();
    if (new_inode == 0) {
        return -1;
    }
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
        struct BlockBuffer tmpbuf;
        memcpy(tmpbuf.buf, &bgdtCache, sizeof(bgdtCache));
        write_blocks(&tmpbuf, 2, 1);
    } else {
        new_node->i_mode = EXT2_S_IFREG;
        new_node->i_size = request->buffer_size;
        uint32_t blocks_needed = (request->buffer_size + BLOCK_SIZE - 1) / BLOCK_SIZE;
        new_node->i_blocks = blocks_needed;
        allocate_node_blocks(request->buf, new_node, new_bgd);
    }
    sync_node(new_node, new_inode);
    uint32_t parent_block = parent_node->i_block[0];
    struct BlockBuffer parentDirBuf;
    read_blocks(&parentDirBuf, parent_block, 1);
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)parentDirBuf.buf;
    struct EXT2DirectoryEntry *last = entry;
    uint32_t offset = 0;
    while (offset < BLOCK_SIZE) {
        last = entry;
        if (offset + entry->rec_len >= BLOCK_SIZE) break;
        offset += entry->rec_len;
        entry = get_next_directory_entry(entry);
        if (!entry) break;
    }
    uint16_t actual_len = get_entry_record_len(last->name_len);
    uint16_t free_space = last->rec_len - actual_len;
    last->rec_len = actual_len;
    struct EXT2DirectoryEntry *newEntry = get_next_directory_entry(last);
    newEntry->inode = new_inode;
    newEntry->name_len = request->name_len;
    newEntry->file_type = is_dir ? EXT2_FT_DIR : EXT2_FT_REG_FILE;
    newEntry->rec_len = free_space;
    char *name_ptr = get_entry_name(newEntry);
    for (uint8_t i = 0; i < request->name_len; i++) {
        name_ptr[i] = request->name[i];
    }
    write_blocks(&parentDirBuf, parent_block, 1);
    sync_metadata();
    return 0;
}

/* Helper Functions */

bool load_inode(uint32_t inode, struct EXT2Inode *inode_struct) {
    uint32_t bgd = inode_to_bgd(inode);
    uint32_t local_index = inode_to_local(inode);
    uint32_t inode_table = bgdtCache.table[bgd].bg_inode_table;
    uint32_t inode_block = inode_table + (local_index / INODES_PER_TABLE);

    struct BlockBuffer buf;
    read_blocks(&buf, inode_block, 1);
    *inode_struct = ((struct EXT2Inode *)buf.buf)[local_index % INODES_PER_TABLE];
    return true;
}

bool find_entry_in_directory(struct EXT2Inode *dir_inode, const char *name, uint8_t name_len) {
    uint32_t blocks = dir_inode->i_blocks;
    for (uint32_t block_index = 0; block_index < blocks; block_index++) {
        uint32_t block_id = dir_inode->i_block[block_index];
        if (block_id == 0) continue;

        struct BlockBuffer dir_buf;
        read_blocks(&dir_buf, block_id, 1);
        uint32_t offset = 0;

        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)((uint8_t *)dir_buf.buf + offset);
            if (entry->inode != 0 && entry->name_len == name_len &&
                memcmp(get_entry_name(entry), name, name_len) == 0) {
                return true; // Entry found
            }
            if (entry->rec_len == 0) break;
            offset += entry->rec_len;
        }
    }
    return false;
}

void initialize_inode(struct EXT2Inode *inode, struct EXT2DriverRequest *request, uint32_t parent_inode, uint32_t new_inode) {
    bool is_directory = (request->buffer_size == 0);
    if (is_directory) {
        init_directory_table(inode, new_inode, parent_inode);
        uint32_t bgd = inode_to_bgd(new_inode);
        bgdtCache.table[bgd].bg_used_dirs_count++;
    } else {
        inode->i_mode = EXT2_S_IFREG;
        inode->i_size = request->buffer_size;
        uint32_t blocks_needed = (request->buffer_size + BLOCK_SIZE - 1) / BLOCK_SIZE;
        inode->i_blocks = blocks_needed;
        allocate_node_blocks(request->buf, inode, inode_to_bgd(new_inode));
    }
    sync_node(inode, new_inode);
}

bool add_entry_to_directory(struct EXT2Inode *dir_inode, uint32_t new_inode, const char *name, uint8_t name_len, bool is_directory) {
    uint32_t dir_block = dir_inode->i_block[0];
    struct BlockBuffer dir_buf;
    read_blocks(&dir_buf, dir_block, 1);

    struct EXT2DirectoryEntry *current_entry = (struct EXT2DirectoryEntry *)dir_buf.buf;
    struct EXT2DirectoryEntry *last_entry = current_entry;
    uint32_t dir_offset = 0;

    while (dir_offset < BLOCK_SIZE) {
        last_entry = current_entry;
        if (dir_offset + current_entry->rec_len >= BLOCK_SIZE) break;
        dir_offset += current_entry->rec_len;
        current_entry = get_next_directory_entry(current_entry);
        if (!current_entry) break;
    }

    uint16_t actual_entry_len = get_entry_record_len(last_entry->name_len);
    uint16_t remaining_space = last_entry->rec_len - actual_entry_len;
    last_entry->rec_len = actual_entry_len;

    struct EXT2DirectoryEntry *new_entry = get_next_directory_entry(last_entry);
    new_entry->inode = new_inode;
    new_entry->name_len = name_len;
    new_entry->file_type = is_directory ? EXT2_FT_DIR : EXT2_FT_REG_FILE;
    new_entry->rec_len = remaining_space;

    char *entry_name_ptr = get_entry_name(new_entry);
    for (uint8_t i = 0; i < name_len; i++) {
        entry_name_ptr[i] = name[i];
    }

    write_blocks(&dir_buf, dir_block, 1);
    return true;
}

// Helper function to find a directory entry and its containing block for modification
static bool find_entry_and_block_for_modification(
    struct EXT2Inode *parent_node_struct, 
    const char *name, 
    uint8_t name_len, 
    struct EXT2DirectoryEntry **found_entry,  // Output: pointer to the entry within the buffer
    struct BlockBuffer *dir_block_buf,        // Output: buffer containing the entry, read from disk
    uint32_t *dir_block_id)                   // Output: block ID of the dir_block_buf
{
    if (!parent_node_struct || !name || !found_entry || !dir_block_buf || !dir_block_id) {
        return false;
    }

    uint32_t num_data_blocks = parent_node_struct->i_blocks;
    for (uint32_t i = 0; i < num_data_blocks; i++) {
        uint32_t current_data_block_id = parent_node_struct->i_block[i];
        if (current_data_block_id == 0) {
            continue; // Skip sparse blocks
        }

        read_blocks(dir_block_buf, current_data_block_id, 1);
        uint32_t offset_in_block = 0;
        while (offset_in_block < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(dir_block_buf->buf, offset_in_block);
            
            // Check for valid entry and name match
            if (entry->inode != 0 && entry->name_len == name_len &&
                memcmp(get_entry_name(entry), name, name_len) == 0) {
                
                *found_entry = entry;
                *dir_block_id = current_data_block_id;
                return true; // Entry found
            }

            if (entry->rec_len == 0) {
                break; // Should not happen in a valid directory block, indicates corruption or end
            }
            offset_in_block += entry->rec_len;
        }
    }
    return false; // Entry not found after checking all data blocks
}

int8_t delete(struct EXT2DriverRequest request) {
    // 1. Validate parent_inode from request
    if (request.parent_inode == 0) {
        return 3; // Invalid parent inode
    }

    // 2. Load parent inode's metadata
    struct EXT2Inode parent_node;
    struct BlockBuffer parent_inode_load_buf; // Buffer used by get_inode
    if (!get_inode(request.parent_inode, &parent_node, &parent_inode_load_buf)) {
        return 3; // Failed to load parent inode
    }

    // 3. Verify parent_inode corresponds to a directory
    if ((parent_node.i_mode & EXT2_S_IFDIR) == 0) {
        return 3; // Parent is not a directory
    }

    // 4. Find the target directory entry and its containing block
    struct EXT2DirectoryEntry *entry_to_delete = NULL;
    struct BlockBuffer dir_entry_block_buf; // Buffer for the directory data block
    uint32_t dir_entry_block_id = 0;

    if (!find_entry_and_block_for_modification(&parent_node, request.name, request.name_len,
                                               &entry_to_delete, &dir_entry_block_buf, &dir_entry_block_id)) {
        return 1; // Entry not found in parent directory
    }

    // Entry found, entry_to_delete points into dir_entry_block_buf.buf

    uint32_t inode_of_entry_to_delete = entry_to_delete->inode;
    uint8_t file_type_of_entry = entry_to_delete->file_type;

    // 5. Perform checks based on whether a directory or file is being deleted
    if (request.is_directory) {
        if (file_type_of_entry != EXT2_FT_DIR) {
            return 1; // Expected a directory, but entry is not a directory
        }
        if (!is_directory_empty(inode_of_entry_to_delete)) {
            return 2; // Directory is not empty
        }
    } else { // Request is to delete a file
        if (file_type_of_entry != EXT2_FT_REG_FILE) {
            return 1; // Expected a file, but entry is not a regular file
        }
    }

    // 6. Deallocate the inode and its associated data blocks
    deallocate_node(inode_of_entry_to_delete);

    // 7. Mark the directory entry as unused by setting its inode to 0
    entry_to_delete->inode = 0;
    // Note: This doesn't compact the directory. The space is marked as unused.

    // 8. Write the modified directory data block back to disk
    write_blocks(&dir_entry_block_buf, dir_entry_block_id, 1);

    // 9. Synchronize filesystem metadata (superblock, BGDT)
    sync_metadata();

    return 0; // Success
}

// Allocate node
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

/* Helper function to deallocate a single block */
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

/* Deallocate direct blocks (i_block[0] to i_block[11]) */
static uint32_t deallocate_direct_blocks(struct EXT2Inode *node, uint32_t remain) {
    for (uint32_t i = 0; i < 12 && remain > 0; i++) {
        uint32_t block_id = node->i_block[i];
        if (block_id != 0) {
            deallocate_single_block(block_id);
        }
        remain--;
    }
    return remain;
}

/* Deallocate singly indirect blocks (i_block[12]) */
static uint32_t deallocate_indirect_blocks(struct EXT2Inode *node, uint32_t remain) {
    if (remain == 0 || node->i_block[12] == 0) {
        return remain;
    }
    
    struct BlockBuffer indBuf;
    read_blocks(&indBuf, node->i_block[12], 1);
    uint32_t *ind_ptrs = (uint32_t *)indBuf.buf;
    uint32_t count = (remain < BLOCK_SIZE/4) ? remain : (BLOCK_SIZE/4);
    
    // Deallocate data blocks pointed by indirect block
    for (uint32_t j = 0; j < count; j++) {
        uint32_t block_id = ind_ptrs[j];
        if (block_id != 0) {
            deallocate_single_block(block_id);
        }
    }
    
    // Deallocate the indirect block itself
    deallocate_single_block(node->i_block[12]);
    
    return (remain > count) ? (remain - count) : 0;
}

/* Deallocate doubly indirect blocks (i_block[13]) */
static uint32_t deallocate_doubly_indirect_blocks(struct EXT2Inode *node, uint32_t remain) {
    if (remain == 0 || node->i_block[13] == 0) {
        return remain;
    }
    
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
            
            // Deallocate data blocks pointed by this indirect block
            for (uint32_t l = 0; l < cnt; l++) {
                uint32_t block_id = ind_ptrs[l];
                if (block_id != 0) {
                    deallocate_single_block(block_id);
                }
            }
            
            // Deallocate the indirect block itself
            deallocate_single_block(ind_block);
            total -= cnt;
        }
    }
    
    // Deallocate the doubly indirect block itself
    deallocate_single_block(node->i_block[13]);
    
    return 0;
}

/* Deallocate inode from inode bitmap */
static void deallocate_inode_bitmap(uint32_t inode) {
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

/* Main deallocate_node function - now modularized */
void deallocate_node(uint32_t inode) {
    if (inode == 0) return;
    
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    
    // Read inode from disk
    struct BlockBuffer buf;
    uint32_t itb = bgdtCache.table[bg].bg_inode_table;
    uint32_t inode_block_index = itb + (local / INODES_PER_TABLE);
    read_blocks(&buf, inode_block_index, 1);
    struct EXT2Inode *node = &((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE];
    
    // Update directory count if this is a directory
    if ((node->i_mode & EXT2_S_IFDIR) != 0) {
        if (bgdtCache.table[bg].bg_used_dirs_count > 0) {
            bgdtCache.table[bg].bg_used_dirs_count--;
        }
    }
    
    // Deallocate all data blocks
    uint32_t remain = node->i_blocks;
    remain = deallocate_direct_blocks(node, remain);
    remain = deallocate_indirect_blocks(node, remain);
    remain = deallocate_doubly_indirect_blocks(node, remain);
    
    // Clear the inode structure in memory and write back
    memset(&((struct EXT2Inode *)buf.buf)[local % INODES_PER_TABLE], 0, sizeof(struct EXT2Inode));
    write_blocks(&buf, inode_block_index, 1);
    
    // Deallocate inode from bitmap
    deallocate_inode_bitmap(inode);
    
    // Sync metadata to disk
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

/* Helper function to update bitmap for block group */
static struct BlockBuffer* update_bitmap_for_group(uint32_t grp, uint32_t *last_bgd, 
                                                   struct BlockBuffer *current_bitmap, 
                                                   struct BlockBuffer *buf) {
    if (!current_bitmap || grp != *last_bgd) {
        if (current_bitmap) {
            write_blocks(current_bitmap, bgdtCache.table[*last_bgd].bg_block_bitmap, 1);
        }
        *last_bgd = grp;
        read_blocks(buf, bgdtCache.table[grp].bg_block_bitmap, 1);
        return buf;
    }
    return current_bitmap;
}

/* Helper function to deallocate a single block with bitmap management */
static void deallocate_block_with_bitmap(uint32_t block_id, struct BlockBuffer **bitmap, 
                                        uint32_t *last_bgd, struct BlockBuffer *buf) {
    if (block_id == 0) return;
    
    uint32_t grp = block_id / BLOCKS_PER_GROUP;
    uint32_t off = block_id % BLOCKS_PER_GROUP;
    
    *bitmap = update_bitmap_for_group(grp, last_bgd, *bitmap, buf);
    
    (*bitmap)->buf[off/8] &= ~(1 << (off % 8));
    
    bgdtCache.table[grp].bg_free_blocks_count++;
    superBlock.s_free_blocks_count++;
}

/* Deallocate direct data blocks (depth 0) */
static void deallocate_direct_data_blocks(uint32_t *locations, uint32_t blocks, 
                                         struct BlockBuffer **bitmap, uint32_t *last_bgd, 
                                         struct BlockBuffer *buf) {
    for (uint32_t i = 0; i < blocks; i++) {
        if (locations[i] == 0) continue;
        
        deallocate_block_with_bitmap(locations[i], bitmap, last_bgd, buf);
        locations[i] = 0;
    }
}

/* Deallocate singly indirect blocks (depth 1) */
static void deallocate_singly_indirect_blocks(uint32_t *locations, uint32_t blocks, 
                                             struct BlockBuffer **bitmap, uint32_t *last_bgd, 
                                             struct BlockBuffer *buf) {
    uint32_t ptr_per_block = BLOCK_SIZE / sizeof(uint32_t);
    struct BlockBuffer ind_buf;
    
    for (uint32_t i = 0; i < blocks && locations[i] != 0; i++) {
        // Read the indirect block
        read_blocks(&ind_buf, locations[i], 1);
        uint32_t *ind_ptrs = (uint32_t *)ind_buf.buf;
        
        // Deallocate data blocks pointed by this indirect block
        uint32_t count = (blocks > ptr_per_block) ? ptr_per_block : blocks;
        deallocate_direct_data_blocks(ind_ptrs, count, bitmap, last_bgd, buf);
        
        // Deallocate the indirect block itself
        deallocate_block_with_bitmap(locations[i], bitmap, last_bgd, buf);
        locations[i] = 0;
    }
}

/* Deallocate doubly indirect blocks (depth 2) */
static void deallocate_double_indirect_blocks(uint32_t *locations, uint32_t blocks, 
                                             struct BlockBuffer **bitmap, uint32_t *last_bgd, 
                                             struct BlockBuffer *buf) {
    uint32_t ptr_per_block = BLOCK_SIZE / sizeof(uint32_t);
    struct BlockBuffer dbl_buf;
    
    for (uint32_t i = 0; i < blocks && locations[i] != 0; i++) {
        // Read the doubly indirect block
        read_blocks(&dbl_buf, locations[i], 1);
        uint32_t *dbl_ptrs = (uint32_t *)dbl_buf.buf;
        
        // Process each indirect block pointer
        for (uint32_t j = 0; j < ptr_per_block && dbl_ptrs[j] != 0; j++) {
            uint32_t remain = (blocks > (j+1)*ptr_per_block) ? ptr_per_block : (blocks - j*ptr_per_block);
            if (remain == 0) break;
            
            // Deallocate this indirect block (which will recursively deallocate its data blocks)
            deallocate_singly_indirect_blocks(&dbl_ptrs[j], 1, bitmap, last_bgd, buf);
        }
        
        // Deallocate the doubly indirect block itself
        deallocate_block_with_bitmap(locations[i], bitmap, last_bgd, buf);
        locations[i] = 0;
    }
}

/* Main deallocate_block function - now modularized */
uint32_t deallocate_block(uint32_t *locations, uint32_t blocks, struct BlockBuffer *bitmap, 
                         uint32_t depth, uint32_t *last_bgd, bool bgd_loaded) {
    (void)bgd_loaded;
    if (locations == NULL || blocks == 0) {
        return *last_bgd;
    }
    
    struct BlockBuffer buf;
    struct BlockBuffer *current_bitmap = bitmap;

    switch (depth) {
        case 0:
            deallocate_direct_data_blocks(locations, blocks, &current_bitmap, last_bgd, &buf);
            break;
            
        case 1:
            deallocate_singly_indirect_blocks(locations, blocks, &current_bitmap, last_bgd, &buf);
            break;
            
        case 2:
            deallocate_double_indirect_blocks(locations, blocks, &current_bitmap, last_bgd, &buf);
            break;
            
        default:
            // Invalid depth, do nothing
            break;
    }

    // Write back the final bitmap if it was modified
    if (current_bitmap) {
        write_blocks(current_bitmap, bgdtCache.table[*last_bgd].bg_block_bitmap, 1);
    }

    return *last_bgd;
}

/* Helper function to allocate a single block */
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
    return 0; // No block found
}

/* Helper function to write data to a block */
static void write_data_to_block(uint32_t block_num, uint8_t *data, uint32_t offset, uint32_t size) {
    struct BlockBuffer dataBuf;
    memset(&dataBuf, 0, BLOCK_SIZE);
    memcpy(dataBuf.buf, data + offset, size);
    write_blocks(&dataBuf, block_num, 1);
}

/* Helper function to store block number in little-endian format */
static void store_block_number(uint8_t *buffer, uint32_t index, uint32_t block_num) {
    buffer[index * 4] = (uint8_t)(block_num & 0xFF);
    buffer[index * 4 + 1] = (uint8_t)((block_num >> 8) & 0xFF);
    buffer[index * 4 + 2] = (uint8_t)((block_num >> 16) & 0xFF);
    buffer[index * 4 + 3] = (uint8_t)((block_num >> 24) & 0xFF);
}

/* Allocate direct blocks (i_block[0] to i_block[11]) */
static uint32_t allocate_direct_blocks(struct EXT2Inode *node, uint8_t *data, 
                                      uint32_t blocks_needed, uint32_t preferred_bgd) {
    uint32_t allocated = 0;
    
    for (uint32_t i = 0; i < 12 && allocated < blocks_needed; i++) {
        uint32_t block_num = allocate_single_block(preferred_bgd);
        if (block_num == 0) break;
        
        node->i_block[i] = block_num;
        
        uint32_t to_copy = (allocated == blocks_needed - 1) ? 
                          (node->i_size % BLOCK_SIZE) : BLOCK_SIZE;
        if (to_copy == 0) to_copy = BLOCK_SIZE;
        
        write_data_to_block(block_num, data, allocated * BLOCK_SIZE, to_copy);
        allocated++;
    }
    
    return allocated;
}

/* Allocate singly indirect blocks (i_block[12]) */
static uint32_t allocate_indirect_blocks(struct EXT2Inode *node, uint8_t *data, 
                                        uint32_t blocks_needed, uint32_t allocated, 
                                        uint32_t preferred_bgd) {
    if (allocated >= blocks_needed) return allocated;
    
    // Allocate the indirect block itself
    uint32_t pointer_block = allocate_single_block(preferred_bgd);
    if (pointer_block == 0) return allocated;
    
    node->i_block[12] = pointer_block;
    
    struct BlockBuffer ptrBuf;
    memset(&ptrBuf, 0, BLOCK_SIZE);
    uint32_t ptr_idx = 0;
    
    while (allocated < blocks_needed && ptr_idx < BLOCK_SIZE/4) {
        uint32_t block_num = allocate_single_block(preferred_bgd);
        if (block_num == 0) break;
        
        store_block_number(ptrBuf.buf, ptr_idx, block_num);
        
        uint32_t to_copy = (allocated == blocks_needed - 1) ? 
                          (node->i_size % BLOCK_SIZE) : BLOCK_SIZE;
        if (to_copy == 0) to_copy = BLOCK_SIZE;
        
        write_data_to_block(block_num, data, allocated * BLOCK_SIZE, to_copy);
        allocated++;
        ptr_idx++;
    }
    
    write_blocks(&ptrBuf, pointer_block, 1);
    return allocated;
}

/* Allocate doubly indirect blocks (i_block[13]) */
static uint32_t allocate_doubly_indirect_blocks(struct EXT2Inode *node, uint8_t *data, 
                                               uint32_t blocks_needed, uint32_t allocated, 
                                               uint32_t preferred_bgd) {
    if (allocated >= blocks_needed) return allocated;
    
    // Allocate the doubly indirect block itself
    uint32_t dbl_block = allocate_single_block(preferred_bgd);
    if (dbl_block == 0) return allocated;
    
    node->i_block[13] = dbl_block;
    
    struct BlockBuffer dblBuf;
    memset(&dblBuf, 0, BLOCK_SIZE);
    uint32_t dbl_idx = 0;
    
    while (allocated < blocks_needed && dbl_idx < BLOCK_SIZE/4) {
        // Allocate an indirect block
        uint32_t ind_block = allocate_single_block(preferred_bgd);
        if (ind_block == 0) break;
        
        store_block_number(dblBuf.buf, dbl_idx, ind_block);
        
        // Fill the indirect block with data blocks
        struct BlockBuffer ptrBuf;
        memset(&ptrBuf, 0, BLOCK_SIZE);
        uint32_t ptr_idx = 0;
        
        while (allocated < blocks_needed && ptr_idx < BLOCK_SIZE/4) {
            uint32_t block_num = allocate_single_block(preferred_bgd);
            if (block_num == 0) break;
            
            store_block_number(ptrBuf.buf, ptr_idx, block_num);
            
            uint32_t to_copy = (allocated == blocks_needed - 1) ? 
                              (node->i_size % BLOCK_SIZE) : BLOCK_SIZE;
            if (to_copy == 0) to_copy = BLOCK_SIZE;
            
            write_data_to_block(block_num, data, allocated * BLOCK_SIZE, to_copy);
            allocated++;
            ptr_idx++;
        }
        
        write_blocks(&ptrBuf, ind_block, 1);
        dbl_idx++;
    }
    
    write_blocks(&dblBuf, dbl_block, 1);
    return allocated;
}

/* Main allocate_node_blocks function - now modularized */
void allocate_node_blocks(void *ptr, struct EXT2Inode *node, uint32_t preferred_bgd) {
    uint8_t *data = (uint8_t *)ptr;
    uint32_t blocks_needed = node->i_blocks;
    uint32_t allocated = 0;
    
    // Allocate direct blocks
    allocated = allocate_direct_blocks(node, data, blocks_needed, preferred_bgd);
    
    // Allocate singly indirect blocks if needed
    if (allocated < blocks_needed) {
        allocated = allocate_indirect_blocks(node, data, blocks_needed, allocated, preferred_bgd);
    }
    
    // Allocate doubly indirect blocks if needed
    if (allocated < blocks_needed) {
        allocated = allocate_doubly_indirect_blocks(node, data, blocks_needed, allocated, preferred_bgd);
    }
    
    sync_metadata();
}

// Debug Purposes
uint32_t get_inode_for_path(const char *path) {
    if (!path || path[0] != '/') return 0;
    if (path[1] == '\0') return 2; // root inode is 2

    char temp[64];
    uint32_t current_inode = 2;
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
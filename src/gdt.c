#include "header/cpu/gdt.h"
#include "header/cpu/interrupt.h"

/**
 * global_descriptor_table, predefined GDT.
 * Initial SegmentDescriptor already set properly according to Intel Manual & OSDev.
 * Table entry : [{Null Descriptor}, {Kernel Code}, {Kernel Data (variable, etc)}, ...].
 */
struct GlobalDescriptorTable global_descriptor_table = {
    .table = {
        //null descriptor
        {
            .segment_low        = 0x0000,
            .base_low           = 0x0000,

            // Next 16-bit (Bit 32 to 47)
            .base_mid           = 0x00,
            .type_bit           = 0x0,
            .non_system         = 0,
            .dpl                = 0,
            .present            = 0,

            // Last 16 bit (48 - 63)
            // Flags dan Segment Limit High (bit 48-55):
            .segment_limit_high = 0x0,
            .available          = 0,
            .long_mode          = 0,
            .defaullt_operation = 0,
            .granularity        = 0,

            .base_high          = 0x0
        },

        // kernel code segment
        {
            .segment_low        = 0xFFFF,
            .base_low           = 0x0000,

            // Next 16-bit (Bit 32 to 47)
            .base_mid           = 0x00,
            .type_bit           = 0b1010,
            .non_system         = 1,
            .dpl                = 0,
            .present            = 1,

            // Last 16 bit (48 - 63)
            // Flags dan Segment Limit High (bit 48-55):
            .segment_limit_high = 0xF,
            .available          = 0,
            .long_mode          = 0,
            .defaullt_operation = 1,
            .granularity        = 1,

            .base_high          = 0x00
        },
        {
            .segment_low        = 0xFFFF,
            .base_low           = 0x0000,

            // Next 16-bit (Bit 32 to 47)
            .base_mid           = 0x00,
            .type_bit           = 0x2,
            .non_system         = 1,
            .dpl                = 0,
            .present            = 1,

            // Last 16 bit (48 - 63)
            // Flags dan Segment Limit High (bit 48-55):
            .segment_limit_high = 0xF,
            .available          = 0,
            .long_mode          = 0,
            .defaullt_operation = 1,
            .granularity        = 1,

            .base_high          = 0x00
        },
        {
            // User Mode Code Segment
            .segment_low = 0xFFFF,
            .base_low = 0x0000,
            .base_mid = 0x00,
            // Access Byte = 0xFA
            .type_bit = 0xFA & 0xF, // 0xA or 1010
            .non_system = (0xFA >> 4) & 0x1, // 1
            .dpl = (0xFA >> 5) & 0x3, // 0b11
            .present = (0xFA >> 7) & 0x1, // 1
            .segment_limit_high = 0xF,
            // Flags = 0xC
            .available = 0xC & 0x1, // 0
            .long_mode = (0xC >> 1) & 0x1, // 0
            .defaullt_operation = (0xC >> 2) & 0x1, // 1
            .granularity = (0xC >> 3) & 0x1, // 1
            .base_high = 0x00

        },
        {
            // User Mode Data Segment
            .segment_low = 0xFFFF,
            .base_low = 0x0000,
            .base_mid = 0x00,
            // Access Byte = 0xF2
            .type_bit = 0xF2 & 0xF, // 0x2 or 0010
            .non_system = (0xF2 >> 4) & 0x1, // 1
            .dpl = (0xF2 >> 5) & 0x3, // 0b11
            .present = (0xF2 >> 7) & 0x1, // 1
            .segment_limit_high = 0xF,
            // Flags = 0xC
            .available = 0xC & 0x1, // 0
            .long_mode = (0xC >> 1) & 0x1, // 0
            .defaullt_operation = (0xC >> 2) & 0x1, // 1
            .granularity = (0xC >> 3) & 0x1, // 1
            .base_high = 0x00
        },
        {
            // Task State Segment
            .segment_limit_high = (sizeof(struct TSSEntry) & (0xF << 16)) >> 16,
            .segment_low = sizeof(struct TSSEntry) & 0xFFFF,
            .base_low = 0,
            .base_mid = 0,
            .base_high = 0,
            .non_system = 0,
            .type_bit = 0x9,
            .dpl = 0,
            .present = 1,
            .defaullt_operation = 1,
            .long_mode = 0,
            .granularity = 0,
            .available = 0,
        }
    }
};

/**
 * _gdt_gdtr, predefined system GDTR.
 * GDT pointed by this variable is already set to point global_descriptor_table above.
 * From: https://wiki.osdev.org/Global_Descriptor_Table, GDTR.size is GDT size minus 1.
 */
struct GDTR _gdt_gdtr = {
    .size = sizeof(global_descriptor_table) - 1,
    .address = &global_descriptor_table
};


void gdt_install_tss(void) {
    uint32_t base = (uint32_t) &_interrupt_tss_entry;
    global_descriptor_table.table[5].base_high = (base & (0xFF << 24)) >> 24;
    global_descriptor_table.table[5].base_mid  = (base & (0xFF << 16)) >> 16;
    global_descriptor_table.table[5].base_low  = base & 0xFFFF;
}


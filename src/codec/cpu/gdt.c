#include "../../header/cpu/gdt.h"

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
        {0}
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


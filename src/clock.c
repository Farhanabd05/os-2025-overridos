#include "header/clock/clock.h"
#include "header/cpu/portio.h"
#include "header/text/framebuffer.h"

#define CURRENT_YEAR 2025

void write_port_byte(int port, int value) {
    asm volatile ("outb %b0, %w1" : : "a" ((char)value), "d" ((unsigned short)port));
}

int read_port_byte(int port) {
    int result;
    asm volatile ("inb %w1, %b0" : "=a" (result) : "d" ((unsigned short)port));
    return result;
}

enum {
    CMOS_ADDRESS_PORT = 0x70,
    CMOS_DATA_PORT    = 0x71
};

int is_rtc_update_in_progress() {
    write_port_byte(CMOS_ADDRESS_PORT, 0x0A);
    return (read_port_byte(CMOS_DATA_PORT) & 0x80);
}

unsigned char read_cmos_register(int register_number) {
    write_port_byte(CMOS_ADDRESS_PORT, register_number);
    return read_port_byte(CMOS_DATA_PORT);
}

void get_real_time_clock(uint8_t* seconds, uint8_t* minutes, uint8_t* hours, uint8_t* day_of_month, uint8_t* month_value, uint32_t* year_value) {
    unsigned char current_second = 0;
    unsigned char current_minute = 0;
    unsigned char current_hour = 0;
    unsigned char current_day = 0;
    unsigned char current_month = 0;
    unsigned int current_year = 0;
    
    unsigned char previous_second;
    unsigned char previous_minute;
    unsigned char previous_hour;
    unsigned char previous_day;
    unsigned char previous_month;
    unsigned int previous_year;
    unsigned char status_register_b;

    while (is_rtc_update_in_progress());
    current_second = read_cmos_register(0x00);
    current_minute = read_cmos_register(0x02);
    current_hour = read_cmos_register(0x04);
    current_day = read_cmos_register(0x07);
    current_month = read_cmos_register(0x08);
    current_year = read_cmos_register(0x09);

    do {
        previous_second = current_second;
        previous_minute = current_minute;
        previous_hour = current_hour;
        previous_day = current_day;
        previous_month = current_month;
        previous_year = current_year;

        while (is_rtc_update_in_progress());
        current_second = read_cmos_register(0x00);
        current_minute = read_cmos_register(0x02);
        current_hour = read_cmos_register(0x04);
        current_day = read_cmos_register(0x07);
        current_month = read_cmos_register(0x08);
        current_year = read_cmos_register(0x09);

    } while( (previous_second != current_second) || (previous_minute != current_minute) || (previous_hour != current_hour) ||
            (previous_day != current_day) || (previous_month != current_month) || (previous_year != current_year));

    status_register_b = read_cmos_register(0x0B);

    if (!(status_register_b & 0x04)) {
        current_second = (current_second & 0x0F) + ((current_second / 16) * 10);
        current_minute = (current_minute & 0x0F) + ((current_minute / 16) * 10);
        current_hour = ( (current_hour & 0x0F) + (((current_hour & 0x70) / 16) * 10) ) | (current_hour & 0x80);
        current_day = (current_day & 0x0F) + ((current_day / 16) * 10);
        current_month = (current_month & 0x0F) + ((current_month / 16) * 10);
        current_year = (current_year & 0x0F) + ((current_year / 16) * 10);
    }

    if (!(status_register_b & 0x02) && (current_hour & 0x80)) {
        current_hour = ((current_hour & 0x7F) + 12) % 24;
    }

    current_year += (CURRENT_YEAR / 100) * 100;
    if(current_year < CURRENT_YEAR) current_year += 100;

    *seconds = current_second;
    *minutes = current_minute;
    *hours = current_hour;
    *day_of_month = current_day;
    *month_value = current_month;
    *year_value = current_year;
}

void delay_seconds(int seconds) {
    for (int i = 0; i < seconds * 1000000; i++) {
        asm volatile("nop");
    }
}

void system_call_clock(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    __asm__ volatile("mov %0, %%ebx" : /* <Empty> */ : "r"(ebx));
    __asm__ volatile("mov %0, %%ecx" : /* <Empty> */ : "r"(ecx));
    __asm__ volatile("mov %0, %%edx" : /* <Empty> */ : "r"(edx));
    __asm__ volatile("mov %0, %%eax" : /* <Empty> */ : "r"(eax));
    __asm__ volatile("int $0x30");
}

int main() {
    uint8_t seconds, minutes, hours, day_of_month, month_value;
    uint32_t year_value;
    char formatted_time[20];
    
    while (1) {
        get_real_time_clock(&seconds, &minutes, &hours, &day_of_month, &month_value, &year_value);
        hours -= 5;
        
        // Format: DD/MM/YYYY HH:MM:SS
        formatted_time[0] = '0' + (day_of_month / 10);
        formatted_time[1] = '0' + (day_of_month % 10);
        formatted_time[2] = '/';
        formatted_time[3] = '0' + (month_value / 10);
        formatted_time[4] = '0' + (month_value % 10);
        formatted_time[5] = '/';
        formatted_time[6] = '0' + ((year_value / 1000) % 10);
        formatted_time[7] = '0' + ((year_value / 100) % 10);
        formatted_time[8] = '0' + ((year_value / 10) % 10);
        formatted_time[9] = '0' + (year_value % 10);
        formatted_time[10] = ' ';
        formatted_time[11] = '0' + (hours / 10);
        formatted_time[12] = '0' + (hours % 10);
        formatted_time[13] = ':';
        formatted_time[14] = '0' + (minutes / 10);
        formatted_time[15] = '0' + (minutes % 10);
        formatted_time[16] = ':';
        formatted_time[17] = '0' + (seconds / 10);
        formatted_time[18] = '0' + (seconds % 10);
        formatted_time[19] = '\0';
        
        system_call_clock(23, (uint32_t)formatted_time, 0, 0);
        delay_seconds(1); 
    }
}
#include "rtc.h"

#define CMOS_ADDR 0x70
#define CMOS_DATA 0x71

static inline void cmos_outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t cmos_inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static int rtc_updating(void) {
    cmos_outb(CMOS_ADDR, 0x0A);
    return (cmos_inb(CMOS_DATA) & 0x80) != 0;
}

static uint8_t rtc_reg(uint8_t reg) {
    cmos_outb(CMOS_ADDR, reg);
    return cmos_inb(CMOS_DATA);
}

static uint8_t bcd_to_bin(uint8_t v) {
    return (uint8_t)(((v & 0x0F)) + ((v >> 4) * 10));
}

void orbis_rtc_read(RtcTime *out) {
    while (rtc_updating()) {
    }
    uint8_t sec = rtc_reg(0x00);
    uint8_t min = rtc_reg(0x02);
    uint8_t hour = rtc_reg(0x04);
    uint8_t day = rtc_reg(0x07);
    uint8_t month = rtc_reg(0x08);
    uint8_t year = rtc_reg(0x09);
    uint8_t reg_b = rtc_reg(0x0B);

    if (!(reg_b & 0x04)) {
        sec = bcd_to_bin(sec);
        min = bcd_to_bin(min);
        hour = (uint8_t)(bcd_to_bin(hour & 0x7F) | (hour & 0x80));
        day = bcd_to_bin(day);
        month = bcd_to_bin(month);
        year = bcd_to_bin(year);
    }

    if (!(reg_b & 0x02) && (hour & 0x80)) {
        hour = (uint8_t)(((hour & 0x7F) + 12) % 24);
    }

    out->year = (uint16_t)(2000 + year);
    out->month = month;
    out->day = day;
    out->hour = hour;
    out->minute = min;
    out->second = sec;
}

uint64_t orbis_rtc_year(void)   { RtcTime t; orbis_rtc_read(&t); return t.year; }
uint64_t orbis_rtc_month(void)  { RtcTime t; orbis_rtc_read(&t); return t.month; }
uint64_t orbis_rtc_day(void)    { RtcTime t; orbis_rtc_read(&t); return t.day; }
uint64_t orbis_rtc_hour(void)   { RtcTime t; orbis_rtc_read(&t); return t.hour; }
uint64_t orbis_rtc_minute(void) { RtcTime t; orbis_rtc_read(&t); return t.minute; }
uint64_t orbis_rtc_second(void) { RtcTime t; orbis_rtc_read(&t); return t.second; }

#ifndef ORBIS_RTC_H
#define ORBIS_RTC_H

#include <stdint.h>

typedef struct RtcTime {
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
} RtcTime;

void orbis_rtc_read(RtcTime *out);
uint64_t orbis_rtc_year(void);
uint64_t orbis_rtc_month(void);
uint64_t orbis_rtc_day(void);
uint64_t orbis_rtc_hour(void);
uint64_t orbis_rtc_minute(void);
uint64_t orbis_rtc_second(void);

#endif /* ORBIS_RTC_H */

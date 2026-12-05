#ifndef DCYC_RTC_H
#define DCYC_RTC_H
struct rtc_time { int year, day, month, hour, min, sec; };
void rtc_read(struct rtc_time *t);      /* BIOS/CMOS real-time clock, 24h, binary */
#endif

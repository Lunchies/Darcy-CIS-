#include "rtc.h"
#include "io.h"

static u8 cmos(u8 reg) { outb(0x70, reg); return inb(0x71); }
static int bcd(int v)  { return (v & 0x0F) + (v >> 4) * 10; }

struct raw { u8 sec, min, hour, day, mon, year; };

static void read_raw(struct raw *r)
{
    while (cmos(0x0A) & 0x80) { }            /* wait while the RTC is updating */
    r->sec = cmos(0x00); r->min = cmos(0x02); r->hour = cmos(0x04);
    r->day = cmos(0x07); r->mon = cmos(0x08); r->year = cmos(0x09);
}

void rtc_read(struct rtc_time *t)
{
    struct raw a, b;
    read_raw(&a);
    for (int i = 0; i < 5; i++) {            /* read twice until both reads agree */
        read_raw(&b);
        if (a.sec == b.sec && a.min == b.min && a.hour == b.hour &&
            a.day == b.day && a.mon == b.mon && a.year == b.year) break;
        a = b;
    }
    u8 sb = cmos(0x0B);
    int pm = a.hour & 0x80;
    int hour = a.hour & 0x7F, min = a.min, sec = a.sec, day = a.day, mon = a.mon, year = a.year;
    if (!(sb & 0x04)) {                       /* BCD mode */
        hour = bcd(hour); min = bcd(min); sec = bcd(sec); day = bcd(day); mon = bcd(mon); year = bcd(year);
    }
    if (!(sb & 0x02)) {                       /* 12-hour mode */
        hour %= 12;
        if (pm) hour += 12;
    }
    year += (year >= 80) ? 1900 : 2000;                 /* two-digit CMOS year */
    if (day < 1 || day > 31) day = 1;
    if (mon < 1 || mon > 12) mon = 1;
    if (hour > 23) hour = 0;
    if (min > 59) min = 0;
    t->year = year; t->day = day; t->month = mon; t->hour = hour; t->min = min; t->sec = sec;
}

#ifndef DCYC_SETTINGS_H
#define DCYC_SETTINGS_H
#define FONT_SCALE_MIN 1    /* 8 px  */
#define FONT_SCALE_MAX 3    /* 24 px */
int  settings_font_scale(void);
void settings_set_font_scale(int scale);   /* clamped to MIN..MAX */
#endif

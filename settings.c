#include "settings.h"
static int font_scale = 1;
int settings_font_scale(void) { return font_scale; }
void settings_set_font_scale(int s)
{
    if (s < FONT_SCALE_MIN) s = FONT_SCALE_MIN;
    if (s > FONT_SCALE_MAX) s = FONT_SCALE_MAX;
    font_scale = s;
}

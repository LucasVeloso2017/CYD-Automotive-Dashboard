#include "touch_filter.h"

bool touch_filter_step(touch_filter_t *f, bool touched, int16_t x, int16_t y)
{
    if (touched) {
        f->off = 0;
        if (!f->pressed && ++f->on >= TOUCH_PRESS_READS) {
            f->pressed = true;
            f->on = 0;
        }
        if (f->pressed) {
            f->x = x;
            f->y = y;
        }
        return f->pressed;
    }

    f->on = 0;
    if (f->pressed && ++f->off >= TOUCH_RELEASE_READS) {
        f->pressed = false;
        f->off = 0;
    }
    return f->pressed;
}

#include "demo.h"

static int on;

void demo_set(int v) { on = v != 0; }
int  demo_mode(void) { return on; }

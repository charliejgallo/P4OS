/* the AdLib's chip; its tables are the PC's memory and go with it */
#include "p3c_port.h"
#include "p3c_int.h"
#pragma GCC optimize("O2")
#include "../core/fmopl.c"
void p3c_opl_reset(void) { num_lock = 0; cur_chip = NULL; TL_TABLE = NULL; }

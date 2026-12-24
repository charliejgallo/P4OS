/* the AdLib's chip; its tables are the PC's memory and go with it */
#include "p3c_port.h"
#include "p3c_int.h"
#pragma GCC optimize("O2")
#include "../core/fmopl.c"
void p3c_opl_reset(void) { num_lock = 0; cur_chip = NULL; TL_TABLE = NULL; }
/* every envelope at its end: n samples of silence, the vibrato going on */
bool p3c_opl_quiet(FM_OPL *o, int n)
{
	for (int c = 0; c < o->max_ch; c++)
		for (int k = 0; k < 2; k++) {
			const OPL_SLOT *s = &o->P_CH[c].SLOT[k];
			if (s->evs || s->evc < EG_OFF) return false;
		}
	o->amsCnt += o->amsIncr * n;
	o->vibCnt += o->vibIncr * n;
	return true;
}

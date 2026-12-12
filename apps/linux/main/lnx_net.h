/*
 * P4OS - Linux: the guest's network through the board's (lnx_net.c).
 * Included after core/rv32.h.
 */
#pragma once

/* Sets host->net_tx and starts the thread; false if there was no memory. */
bool lnx_net_start(rv32_host_t *host);
void lnx_net_stop(void);
/* From the worker, between slices: the frames waiting go to the guest. */
void lnx_net_poll(rv32_t *m);
/* frames to and from the guest since the last call */
void lnx_net_stats(uint32_t *in, uint32_t *out);

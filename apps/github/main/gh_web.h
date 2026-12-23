/* P4OS - GitHub client: the portal's page, the app's side (gh_web.c) */
#pragma once

#include "gh_net.h"

void gh_web_tick(void);
void gh_web_stop(void);
bool gh_web_job(gh_job_t *j);            /* false: it is not of the page's */

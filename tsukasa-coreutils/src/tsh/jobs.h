/*
 * Project Tsukasa - tsh Job Control Manager Header
 *
 * Copyright (C) 2025-2026 frosty (@enafrosty) and Project Tsukasa contributors.
 *
 * Project Tsukasa was created and is maintained by frosty (@enafrosty).
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version. See the top-level LICENSE file.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 */

#ifndef _TSH_JOBS_H
#define _TSH_JOBS_H

#include "shell.h"

void jobs_init(tsh_state_t *sh);
void jobs_cleanup(tsh_state_t *sh);
void jobs_reset_child_signals(void);

tsh_job_t *jobs_add(tsh_state_t *sh, pid_t pgid, const pid_t *pids, int pid_count,
                    tsh_job_state_t state, const char *cmd_str);
void jobs_remove(tsh_job_t *job);

void jobs_give_tty(tsh_state_t *sh, pid_t pgid);
void jobs_reclaim_tty(tsh_state_t *sh);

void jobs_reap(tsh_state_t *sh, int notify);
int jobs_wait_fg(tsh_state_t *sh, tsh_job_t *job);

void jobs_print(tsh_state_t *sh, int out_fd, int long_fmt);
int jobs_fg(tsh_state_t *sh, const char *spec, int err_fd);
int jobs_bg(tsh_state_t *sh, const char *spec, int out_fd, int err_fd);
int jobs_wait_cmd(tsh_state_t *sh, int argc, char **argv, int err_fd);

#endif /* _TSH_JOBS_H */

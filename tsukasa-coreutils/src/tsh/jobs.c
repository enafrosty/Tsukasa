/*
 * Project Tsukasa - tsh Job Control Manager Implementation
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

#include "jobs.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <ctype.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

static void sigchld_handler(int sig)
{
    (void)sig;
    g_sigchld_pending = 1;
}

static void sigint_handler(int sig)
{
    (void)sig;
    g_sigint_pending = 1;
}

static void install_signal(int sig, sighandler_t fn)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = fn;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    (void)sigaction(sig, &sa, NULL);
}

static int wstatus_to_code(int wstatus)
{
    if (WIFEXITED(wstatus))
        return WEXITSTATUS(wstatus);
    if (WIFSIGNALED(wstatus))
        return 128 + WTERMSIG(wstatus);
    if (WIFSTOPPED(wstatus))
        return 128 + WSTOPSIG(wstatus);
    return 1;
}

void jobs_init(tsh_state_t *sh)
{
    if (!sh)
        return;

    if (sh->interactive && !sh->in_subshell && isatty(STDIN_FILENO)) {
        int tfd = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 16);
        if (tfd < 0)
            tfd = STDIN_FILENO;
        sh->tty_fd = tfd;

        install_signal(SIGINT, SIG_IGN);
        install_signal(SIGQUIT, SIG_IGN);
        install_signal(SIGTSTP, SIG_IGN);
        install_signal(SIGTTIN, SIG_IGN);
        install_signal(SIGTTOU, SIG_IGN);
        install_signal(SIGCHLD, sigchld_handler);

        pid_t me = getpid();
        (void)setpgid(me, me);
        sh->shell_pgid = getpgrp();

        if (tcgetpgrp(sh->tty_fd) < 0) {
            if (getsid(0) != me)
                (void)setsid();
            (void)ioctl(sh->tty_fd, TIOCSCTTY, 0);
            sh->shell_pgid = getpgrp();
        }
        (void)tcsetpgrp(sh->tty_fd, sh->shell_pgid);

        if (tcgetattr(sh->tty_fd, &sh->orig_termios) == 0)
            sh->have_termios = 1;

        sh->job_control = 1;
    } else if (!sh->in_subshell) {
        install_signal(SIGCHLD, sigchld_handler);
        if (sh->interactive) {
            install_signal(SIGINT, sigint_handler);
            install_signal(SIGTSTP, SIG_IGN);
        }
    }
}

void jobs_cleanup(tsh_state_t *sh)
{
    if (!sh)
        return;
    if (sh->tty_fd > 2) {
        close(sh->tty_fd);
        sh->tty_fd = -1;
    }
}

void jobs_reset_child_signals(void)
{
    install_signal(SIGINT, SIG_DFL);
    install_signal(SIGQUIT, SIG_DFL);
    install_signal(SIGTSTP, SIG_DFL);
    install_signal(SIGTTIN, SIG_DFL);
    install_signal(SIGTTOU, SIG_DFL);
    install_signal(SIGCHLD, SIG_DFL);
}

void jobs_give_tty(tsh_state_t *sh, pid_t pgid)
{
    if (!sh || !sh->job_control || sh->tty_fd < 0 || pgid <= 0)
        return;
    (void)tcsetpgrp(sh->tty_fd, pgid);
}

void jobs_reclaim_tty(tsh_state_t *sh)
{
    if (!sh)
        return;
    if (sh->job_control && sh->tty_fd >= 0 && sh->shell_pgid > 0)
        (void)tcsetpgrp(sh->tty_fd, sh->shell_pgid);
    if (sh->have_termios && sh->tty_fd >= 0)
        (void)tcsetattr(sh->tty_fd, TCSADRAIN, &sh->orig_termios);
}

static int find_free_job_slot(tsh_state_t *sh)
{
    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        if (!sh->jobs[i].used)
            return i;
    }
    return -1;
}

static void recompute_next_job_id(tsh_state_t *sh)
{
    int max_id = 0;
    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        if (sh->jobs[i].used && sh->jobs[i].id > max_id)
            max_id = sh->jobs[i].id;
    }
    sh->next_job_id = max_id + 1;
}

tsh_job_t *jobs_add(tsh_state_t *sh, pid_t pgid, const pid_t *pids, int pid_count,
                    tsh_job_state_t state, const char *cmd_str)
{
    if (!sh)
        return NULL;
    int slot = find_free_job_slot(sh);
    if (slot < 0)
        return NULL;

    tsh_job_t *j = &sh->jobs[slot];
    memset(j, 0, sizeof(*j));
    j->used = 1;
    j->id = sh->next_job_id++;
    j->pgid = pgid;
    j->pid_count = (pid_count > TSH_MAX_PIPE_PROCS) ? TSH_MAX_PIPE_PROCS : pid_count;
    for (int i = 0; i < j->pid_count; i++) {
        j->pids[i] = pids[i];
        j->pid_alive[i] = (pids[i] > 0) ? 1 : 0;
    }
    j->state = state;
    j->notified = (state == JOB_RUNNING) ? 1 : 0;
    j->cmd_str = tsh_strdup(cmd_str ? cmd_str : "");
    return j;
}

void jobs_remove(tsh_job_t *job)
{
    if (!job || !job->used)
        return;
    free(job->cmd_str);
    memset(job, 0, sizeof(*job));
}

static void update_job_with_pid_status(tsh_job_t *j, pid_t pid, int wstatus)
{
    int found = 0;
    int any_alive = 0;

    for (int i = 0; i < j->pid_count; i++) {
        if (j->pids[i] == pid) {
            found = 1;
            if (WIFSTOPPED(wstatus)) {
                j->state = JOB_STOPPED;
                j->notified = 0;
                j->last_status = wstatus_to_code(wstatus);
            } else if (WIFCONTINUED(wstatus)) {
                j->state = JOB_RUNNING;
                j->notified = 0;
            } else {
                j->pid_alive[i] = 0;
                if (i == j->pid_count - 1)
                    j->last_status = wstatus_to_code(wstatus);
            }
        }
        if (j->pid_alive[i])
            any_alive = 1;
    }

    if (found && !any_alive) {
        j->state = JOB_DONE;
        j->notified = 0;
    }
}

static void record_pid_status(tsh_state_t *sh, pid_t pid, int wstatus)
{
    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        if (!sh->jobs[i].used)
            continue;
        for (int k = 0; k < sh->jobs[i].pid_count; k++) {
            if (sh->jobs[i].pids[k] == pid) {
                update_job_with_pid_status(&sh->jobs[i], pid, wstatus);
                return;
            }
        }
    }
}

void jobs_reap(tsh_state_t *sh, int notify)
{
    if (!sh)
        return;

    g_sigchld_pending = 0;

    for (;;) {
        int st = 0;
        pid_t pid = waitpid(-1, &st, WNOHANG | WUNTRACED | WCONTINUED);
        if (pid <= 0)
            break;
        record_pid_status(sh, pid, st);
    }

    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        tsh_job_t *j = &sh->jobs[i];
        if (!j->used)
            continue;
        if (j->state == JOB_DONE) {
            if (notify && sh->interactive && !j->notified) {
                dprintf(STDERR_FILENO, "[%d]  Done                    %s\n",
                        j->id, j->cmd_str ? j->cmd_str : "");
            }
            jobs_remove(j);
        } else if (j->state == JOB_STOPPED && notify && sh->interactive && !j->notified) {
            dprintf(STDERR_FILENO, "[%d]+ Stopped                 %s\n",
                    j->id, j->cmd_str ? j->cmd_str : "");
            j->notified = 1;
        }
    }
    recompute_next_job_id(sh);
}

static int job_has_alive_pid(const tsh_job_t *job)
{
    for (int i = 0; i < job->pid_count; i++) {
        if (job->pid_alive[i])
            return 1;
    }
    return 0;
}

int jobs_wait_fg(tsh_state_t *sh, tsh_job_t *job)
{
    if (!sh || !job)
        return 1;

    int last_sig_nl = 0;

    while (job->used && job->state == JOB_RUNNING && job_has_alive_pid(job)) {
        int st = 0;
        pid_t wp = waitpid(-job->pgid, &st, WUNTRACED);
        if (wp < 0 && errno == ECHILD) {
            pid_t fallback = -1;
            for (int i = 0; i < job->pid_count; i++) {
                if (job->pid_alive[i]) {
                    fallback = job->pids[i];
                    break;
                }
            }
            if (fallback > 0)
                wp = waitpid(fallback, &st, WUNTRACED);
        }
        if (wp < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (wp == 0)
            break;
        if (WIFSIGNALED(st) && WTERMSIG(st) == SIGINT)
            last_sig_nl = 1;
        update_job_with_pid_status(job, wp, st);
    }

    jobs_reclaim_tty(sh);

    if (job->state == JOB_STOPPED) {
        job->notified = 1;
        if (sh->interactive) {
            dprintf(STDERR_FILENO, "\n[%d]+ Stopped                 %s\n",
                    job->id, job->cmd_str ? job->cmd_str : "");
        }
        return job->last_status;
    }

    if (sh->interactive && last_sig_nl)
        write(STDERR_FILENO, "\n", 1);

    int rc = job->last_status;
    jobs_remove(job);
    recompute_next_job_id(sh);
    return rc;
}

static tsh_job_t *find_job_by_spec(tsh_state_t *sh, const char *spec)
{
    if (!spec || !spec[0] || strcmp(spec, "%") == 0 ||
        strcmp(spec, "%+") == 0 || strcmp(spec, "%%") == 0) {
        tsh_job_t *best_stopped = NULL;
        tsh_job_t *best_any = NULL;
        for (int i = 0; i < TSH_MAX_JOBS; i++) {
            if (!sh->jobs[i].used)
                continue;
            if (sh->jobs[i].state == JOB_STOPPED &&
                (!best_stopped || sh->jobs[i].id > best_stopped->id)) {
                best_stopped = &sh->jobs[i];
            }
            if (!best_any || sh->jobs[i].id > best_any->id)
                best_any = &sh->jobs[i];
        }
        return best_stopped ? best_stopped : best_any;
    }

    const char *s = spec;
    if (s[0] == '%')
        s++;

    if (isdigit((unsigned char)s[0])) {
        int id = atoi(s);
        for (int i = 0; i < TSH_MAX_JOBS; i++) {
            if (sh->jobs[i].used && sh->jobs[i].id == id)
                return &sh->jobs[i];
        }
        return NULL;
    }

    size_t slen = strlen(s);
    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        if (sh->jobs[i].used && sh->jobs[i].cmd_str &&
            strncmp(sh->jobs[i].cmd_str, s, slen) == 0) {
            return &sh->jobs[i];
        }
    }
    return NULL;
}

void jobs_print(tsh_state_t *sh, int out_fd, int long_fmt)
{
    jobs_reap(sh, 0);
    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        tsh_job_t *j = &sh->jobs[i];
        if (!j->used)
            continue;
        const char *st_str = (j->state == JOB_STOPPED) ? "Stopped" :
                             (j->state == JOB_DONE)    ? "Done" : "Running";
        if (long_fmt) {
            dprintf(out_fd, "[%d]  %ld %-10s %s\n",
                    j->id, (long)j->pgid, st_str, j->cmd_str ? j->cmd_str : "");
        } else {
            dprintf(out_fd, "[%d]  %-10s %s\n",
                    j->id, st_str, j->cmd_str ? j->cmd_str : "");
        }
    }
}

int jobs_fg(tsh_state_t *sh, const char *spec, int err_fd)
{
    jobs_reap(sh, 0);
    tsh_job_t *j = find_job_by_spec(sh, spec);
    if (!j) {
        dprintf(err_fd, "tsh: fg: %s: no such job\n", spec ? spec : "current");
        return 1;
    }

    if (sh->interactive)
        dprintf(STDOUT_FILENO, "%s\n", j->cmd_str ? j->cmd_str : "");

    jobs_give_tty(sh, j->pgid);
    if (j->state == JOB_STOPPED) {
        j->state = JOB_RUNNING;
        j->notified = 1;
        if (kill(-j->pgid, SIGCONT) != 0)
            (void)kill(j->pgid, SIGCONT);
    }

    return jobs_wait_fg(sh, j);
}

int jobs_bg(tsh_state_t *sh, const char *spec, int out_fd, int err_fd)
{
    jobs_reap(sh, 0);
    tsh_job_t *j = find_job_by_spec(sh, spec);
    if (!j) {
        dprintf(err_fd, "tsh: bg: %s: no such job\n", spec ? spec : "current");
        return 1;
    }

    if (j->state == JOB_STOPPED) {
        j->state = JOB_RUNNING;
        j->notified = 1;
        if (kill(-j->pgid, SIGCONT) != 0)
            (void)kill(j->pgid, SIGCONT);
        if (sh->interactive)
            dprintf(out_fd, "[%d]+ %s &\n", j->id, j->cmd_str ? j->cmd_str : "");
    }
    return 0;
}

int jobs_wait_cmd(tsh_state_t *sh, int argc, char **argv, int err_fd)
{
    if (argc <= 1) {
        int last = 0;
        for (;;) {
            int any_running = 0;
            for (int i = 0; i < TSH_MAX_JOBS; i++) {
                if (sh->jobs[i].used && sh->jobs[i].state == JOB_RUNNING) {
                    any_running = 1;
                    break;
                }
            }
            if (!any_running)
                break;

            int st = 0;
            pid_t wp = waitpid(-1, &st, WUNTRACED);
            if (wp < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            record_pid_status(sh, wp, st);
        }
        jobs_reap(sh, 0);
        return last;
    }

    int last_rc = 0;
    for (int a = 1; a < argc; a++) {
        if (argv[a][0] == '%') {
            tsh_job_t *j = find_job_by_spec(sh, argv[a]);
            if (!j) {
                dprintf(err_fd, "tsh: wait: %s: no such job\n", argv[a]);
                last_rc = 127;
                continue;
            }
            while (j->used && j->state == JOB_RUNNING && job_has_alive_pid(j)) {
                int st = 0;
                pid_t wp = waitpid(-j->pgid, &st, WUNTRACED);
                if (wp < 0) {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                update_job_with_pid_status(j, wp, st);
            }
            last_rc = j->last_status;
            if (j->state == JOB_DONE)
                jobs_remove(j);
        } else {
            pid_t target = (pid_t)atol(argv[a]);
            if (target <= 0) {
                last_rc = 127;
                continue;
            }
            int st = 0;
            for (;;) {
                pid_t wp = waitpid(target, &st, 0);
                if (wp < 0) {
                    if (errno == EINTR)
                        continue;
                    last_rc = 127;
                    break;
                }
                last_rc = wstatus_to_code(st);
                record_pid_status(sh, wp, st);
                break;
            }
            jobs_reap(sh, 0);
        }
    }
    return last_rc;
}

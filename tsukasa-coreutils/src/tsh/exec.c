/*
 * Project Tsukasa - tsh Execution Engine Implementation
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

#include "exec.h"
#include "parser.h"
#include "expand.h"
#include "builtins.h"
#include "jobs.h"
#include "vars.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/poll.h>

int g_last_exit_status = 0;
int g_exit_requested = 0;

char *exec_resolve_path(tsh_state_t *sh, const char *cmd)
{
    if (!cmd || cmd[0] == '\0')
        return NULL;

    if (strchr(cmd, '/')) {
        struct stat st;
        if (stat(cmd, &st) == 0)
            return tsh_strdup(cmd);
        return NULL;
    }

    const char *path_env = sh ? var_get(sh, "PATH") : env_get("PATH");
    if (!path_env || path_env[0] == '\0')
        path_env = "/bin:/usr/bin:/sbin:.";

    char *path_copy = tsh_strdup(path_env);
    if (!path_copy)
        return NULL;

    char *token = path_copy;
    char candidate[1024];

    while (token) {
        char *colon = strchr(token, ':');
        if (colon)
            *colon = '\0';

        const char *dir = token[0] ? token : ".";
        size_t dir_len = strlen(dir);
        size_t cmd_len = strlen(cmd);

        if (dir_len + 1 + cmd_len < sizeof(candidate)) {
            memcpy(candidate, dir, dir_len);
            candidate[dir_len] = '/';
            memcpy(candidate + dir_len + 1, cmd, cmd_len);
            candidate[dir_len + 1 + cmd_len] = '\0';

            struct stat st;
            if (stat(candidate, &st) == 0 && S_ISREG(st.st_mode)) {
                free(path_copy);
                return tsh_strdup(candidate);
            }
        }

        if (colon)
            token = colon + 1;
        else
            break;
    }

    free(path_copy);
    return NULL;
}

/* ---- Redirection Saving & Application ---- */

#define MAX_SAVED_FDS 16

typedef struct saved_fd_entry {
    int orig_fd;
    int saved_fd;
    int was_open;
} saved_fd_entry_t;

typedef struct redir_save {
    saved_fd_entry_t entries[MAX_SAVED_FDS];
    int count;
} redir_save_t;

static void save_fd_for_restore(redir_save_t *rs, int target_fd)
{
    if (!rs)
        return;
    for (int i = 0; i < rs->count; i++) {
        if (rs->entries[i].orig_fd == target_fd)
            return;
    }
    if (rs->count >= MAX_SAVED_FDS)
        return;
    int s = fcntl(target_fd, F_DUPFD_CLOEXEC, 16);
    rs->entries[rs->count].orig_fd = target_fd;
    rs->entries[rs->count].saved_fd = s;
    rs->entries[rs->count].was_open = (s >= 0) ? 1 : 0;
    rs->count++;
}

static void restore_saved_fds(redir_save_t *rs)
{
    if (!rs)
        return;
    for (int i = rs->count - 1; i >= 0; i--) {
        if (rs->entries[i].was_open) {
            if (rs->entries[i].saved_fd != rs->entries[i].orig_fd) {
                (void)dup2(rs->entries[i].saved_fd, rs->entries[i].orig_fd);
                close(rs->entries[i].saved_fd);
            }
        } else {
            close(rs->entries[i].orig_fd);
        }
    }
    rs->count = 0;
}

static int apply_heredoc_fd(tsh_state_t *sh, const tsh_redir_t *r, int target_fd)
{
    char *body = NULL;
    if (r->heredoc_expand) {
        if (expand_heredoc_body(sh, r->target ? r->target : "", &body) != 0)
            return -1;
    } else {
        body = tsh_strdup(r->target ? r->target : "");
    }
    if (!body)
        return -1;

    size_t len = strlen(body);
    int pfd[2];
    if (pipe(pfd) != 0) {
        dprintf(STDERR_FILENO, "tsh: pipe: %s\n", strerror(errno));
        free(body);
        return -1;
    }

    if (len <= 4096) {
        size_t off = 0;
        while (off < len) {
            ssize_t w = write(pfd[1], body + off, len - off);
            if (w < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            off += (size_t)w;
        }
        close(pfd[1]);
    } else {
        pid_t fpid = fork();
        if (fpid == 0) {
            close(pfd[0]);
            size_t off = 0;
            while (off < len) {
                ssize_t w = write(pfd[1], body + off, len - off);
                if (w < 0) {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                off += (size_t)w;
            }
            close(pfd[1]);
            _exit(0);
        }
        close(pfd[1]);
    }

    free(body);
    if (pfd[0] != target_fd) {
        if (dup2(pfd[0], target_fd) < 0) {
            dprintf(STDERR_FILENO, "tsh: dup2: %s\n", strerror(errno));
            close(pfd[0]);
            return -1;
        }
        close(pfd[0]);
    }
    return 0;
}

static int apply_redirs(tsh_state_t *sh, const tsh_redir_t *redirs, int count, redir_save_t *rs)
{
    for (int i = 0; i < count; i++) {
        const tsh_redir_t *r = &redirs[i];

        if (r->op == REDIR_HEREDOC || r->op == REDIR_HEREDOC_STRIP) {
            if (rs)
                save_fd_for_restore(rs, r->fd);
            if (apply_heredoc_fd(sh, r, r->fd) != 0)
                return -1;
            continue;
        }

        char *target = NULL;
        if (expand_word_nosplit(sh, r->target, &target, NULL) != 0)
            return -1;

        if (r->op == REDIR_DUP_IN || r->op == REDIR_DUP_OUT) {
            if (rs)
                save_fd_for_restore(rs, r->fd);
            if (strcmp(target, "-") == 0) {
                close(r->fd);
            } else {
                char *endp = NULL;
                long src_fd = strtol(target, &endp, 10);
                if (!target[0] || (endp && *endp != '\0') || src_fd < 0) {
                    dprintf(STDERR_FILENO, "tsh: %s: bad file descriptor\n", target);
                    free(target);
                    return -1;
                }
                if ((int)src_fd != r->fd && dup2((int)src_fd, r->fd) < 0) {
                    dprintf(STDERR_FILENO, "tsh: %d: %s\n", (int)src_fd, strerror(errno));
                    free(target);
                    return -1;
                }
            }
            free(target);
            continue;
        }

        if (r->op == REDIR_OUT_BOTH || r->op == REDIR_APPEND_BOTH) {
            if (rs) {
                save_fd_for_restore(rs, STDOUT_FILENO);
                save_fd_for_restore(rs, STDERR_FILENO);
            }
            int flags = O_WRONLY | O_CREAT |
                        (r->op == REDIR_APPEND_BOTH ? O_APPEND : O_TRUNC);
            int fd = open(target, flags, 0644);
            if (fd < 0) {
                dprintf(STDERR_FILENO, "tsh: %s: %s\n", target, strerror(errno));
                free(target);
                return -1;
            }
            if (fd != STDOUT_FILENO)
                (void)dup2(fd, STDOUT_FILENO);
            if (fd != STDERR_FILENO)
                (void)dup2(fd, STDERR_FILENO);
            if (fd > STDERR_FILENO)
                close(fd);
            free(target);
            continue;
        }

        if (rs)
            save_fd_for_restore(rs, r->fd);

        int flags = 0;
        if (r->op == REDIR_IN)
            flags = O_RDONLY;
        else if (r->op == REDIR_OUT)
            flags = O_WRONLY | O_CREAT | O_TRUNC;
        else
            flags = O_WRONLY | O_CREAT | O_APPEND;

        int fd = open(target, flags, 0644);
        if (fd < 0) {
            dprintf(STDERR_FILENO, "tsh: %s: %s\n", target, strerror(errno));
            free(target);
            return -1;
        }
        if (fd != r->fd) {
            if (dup2(fd, r->fd) < 0) {
                dprintf(STDERR_FILENO, "tsh: dup2: %s\n", strerror(errno));
                close(fd);
                free(target);
                return -1;
            }
            close(fd);
        }
        free(target);
    }
    return 0;
}

/* ---- Helpers for Command Execution ---- */

static void check_pending_signals(tsh_state_t *sh)
{
    if (g_sigchld_pending)
        jobs_reap(sh, 0);

    if (g_sigint_pending) {
        g_sigint_pending = 0;
        if (sh->traps[SIGINT]) {
            char *act = tsh_strdup(sh->traps[SIGINT]);
            if (act) {
                (void)exec_string_state(sh, act);
                free(act);
            }
        }
    }
}

static int exec_external_direct(tsh_state_t *sh, char **argv, int argc)
{
    (void)argc;
    const char *cmd = argv[0];
    if (!cmd || !cmd[0])
        return 127;

    if (strchr(cmd, '/')) {
        struct stat st;
        if (stat(cmd, &st) != 0) {
            dprintf(STDERR_FILENO, "tsh: %s: %s\n", cmd, strerror(errno));
            return 127;
        }
        if (S_ISDIR(st.st_mode)) {
            dprintf(STDERR_FILENO, "tsh: %s: Is a directory\n", cmd);
            return 126;
        }
        execve(cmd, argv, vars_build_envp(sh));
        if (errno == ENOEXEC) {
            sh->in_subshell = 1;
            sh->interactive = 0;
            sh->job_control = 0;
            if (argc > 1)
                var_set_positional(sh, argv + 1, argc - 1);
            return exec_script_file(sh, cmd, 0);
        }
        dprintf(STDERR_FILENO, "tsh: %s: %s\n", cmd, strerror(errno));
        return 126;
    }

    char *resolved = exec_resolve_path(sh, cmd);
    if (!resolved) {
        dprintf(STDERR_FILENO, "tsh: %s: command not found\n", cmd);
        return 127;
    }

    execve(resolved, argv, vars_build_envp(sh));
    if (errno == ENOEXEC) {
        sh->in_subshell = 1;
        sh->interactive = 0;
        sh->job_control = 0;
        if (argc > 1)
            var_set_positional(sh, argv + 1, argc - 1);
        int rc = exec_script_file(sh, resolved, 0);
        free(resolved);
        return rc;
    }
    dprintf(STDERR_FILENO, "tsh: %s: %s\n", resolved, strerror(errno));
    free(resolved);
    return 126;
}

static void save_and_apply_temp_assigns(tsh_state_t *sh, const tsh_assign_t *assigns,
                                        int count, int persistent,
                                        tsh_local_saved_t *saved_out, int *saved_cnt)
{
    *saved_cnt = 0;
    for (int i = 0; i < count; i++) {
        char *val = NULL;
        if (expand_word_nosplit(sh, assigns[i].value, &val, NULL) != 0)
            continue;
        if (!persistent && i < 16) {
            saved_out[*saved_cnt].name = tsh_strdup(assigns[i].name);
            const char *old = var_get(sh, assigns[i].name);
            if (old) {
                saved_out[*saved_cnt].existed = 1;
                saved_out[*saved_cnt].old_value = tsh_strdup(old);
            } else {
                saved_out[*saved_cnt].existed = 0;
                saved_out[*saved_cnt].old_value = NULL;
            }
            (*saved_cnt)++;
        }
        var_set(sh, assigns[i].name, val ? val : "", persistent ? 0 : 1);
        free(val);
    }
}

static void restore_temp_assigns(tsh_state_t *sh, tsh_local_saved_t *saved, int count)
{
    for (int i = count - 1; i >= 0; i--) {
        if (saved[i].existed)
            var_set(sh, saved[i].name, saved[i].old_value ? saved[i].old_value : "", 0);
        else
            var_unset(sh, saved[i].name);
        free(saved[i].name);
        free(saved[i].old_value);
    }
}

static int expand_cmd_words(tsh_state_t *sh, tsh_node_t *node, tsh_strvec_t *argv_out,
                            int *cmdsub_ran)
{
    tsh_strvec_init(argv_out);
    int any_sub = 0;

    for (int i = 0; i < node->u.cmd.word_count; i++) {
        int sub = 0;
        if (expand_word_to_fields(sh, node->u.cmd.words[i], argv_out, &sub) != 0) {
            tsh_strvec_free(argv_out);
            return -1;
        }
        if (sub)
            any_sub = 1;
    }

    /* Simple alias substitution when first raw word is an unquoted alias */
    if (node->u.cmd.word_count > 0 && argv_out->count > 0) {
        const char *al = alias_get(sh, node->u.cmd.words[0]);
        if (al && strcmp(node->u.cmd.words[0], argv_out->items[0]) == 0) {
            tsh_strvec_t al_words;
            tsh_strvec_init(&al_words);
            char *copy = tsh_strdup(al);
            char *savep = NULL;
            for (char *tok = strtok_r(copy, " \t", &savep); tok;
                 tok = strtok_r(NULL, " \t", &savep)) {
                tsh_strvec_push(&al_words, tok);
            }
            free(copy);
            if (al_words.count > 0) {
                tsh_strvec_t merged;
                tsh_strvec_init(&merged);
                for (int k = 0; k < al_words.count; k++)
                    tsh_strvec_push(&merged, al_words.items[k]);
                for (int k = 1; k < argv_out->count; k++)
                    tsh_strvec_push(&merged, argv_out->items[k]);
                tsh_strvec_free(argv_out);
                *argv_out = merged;
            }
            tsh_strvec_free(&al_words);
        }
    }

    if (cmdsub_ran)
        *cmdsub_ran = any_sub;
    return 0;
}

static void trace_command(tsh_state_t *sh, int argc, char **argv)
{
    if (!sh->flag_xtrace || argc <= 0)
        return;
    dprintf(STDERR_FILENO, "+");
    for (int i = 0; i < argc; i++)
        dprintf(STDERR_FILENO, " %s", argv[i]);
    dprintf(STDERR_FILENO, "\n");
}

static int exec_function_call(tsh_state_t *sh, tsh_node_t *fn_body,
                              int argc, char **argv)
{
    if (var_push_scope(sh, argv + 1, argc > 1 ? argc - 1 : 0) != 0)
        return 1;
    sh->func_depth++;
    int rc = exec_node(sh, fn_body);
    if (sh->return_requested) {
        rc = sh->return_code;
        sh->return_requested = 0;
    }
    sh->func_depth--;
    var_pop_scope(sh);
    return rc;
}

static int exec_simple_cmd(tsh_state_t *sh, tsh_node_t *node, int in_child)
{
    tsh_strvec_t argv_vec;
    int cmdsub_ran = 0;

    if (expand_cmd_words(sh, node, &argv_vec, &cmdsub_ran) != 0)
        return 1;

    int argc = argv_vec.count;
    char **argv = argv_vec.items;

    if (argc == 0) {
        redir_save_t rs;
        rs.count = 0;
        int rc = cmdsub_ran ? sh->last_status : 0;
        if (node->redir_count > 0) {
            if (apply_redirs(sh, node->redirs, node->redir_count, &rs) != 0)
                rc = 1;
            restore_saved_fds(&rs);
        }
        for (int i = 0; i < node->u.cmd.assign_count; i++) {
            int asub = 0;
            char *val = NULL;
            if (expand_word_nosplit(sh, node->u.cmd.assigns[i].value, &val, &asub) != 0) {
                rc = 1;
                continue;
            }
            if (asub)
                rc = sh->last_status;
            var_set(sh, node->u.cmd.assigns[i].name, val ? val : "", 0);
            free(val);
        }
        tsh_strvec_free(&argv_vec);
        return rc;
    }

    trace_command(sh, argc, argv);

    /* Special case: bare `exec` with no sub-command mutates shell FDs permanently */
    if (strcmp(argv[0], "exec") == 0 && argc == 1) {
        int rc = (apply_redirs(sh, node->redirs, node->redir_count, NULL) == 0) ? 0 : 1;
        tsh_strvec_free(&argv_vec);
        return rc;
    }

    tsh_node_t *fn_body = func_get(sh, argv[0]);
    int is_builtin = (!fn_body && builtin_lookup(argv[0]));

    if (fn_body || is_builtin || in_child) {
        redir_save_t rs;
        rs.count = 0;
        if (node->redir_count > 0) {
            if (apply_redirs(sh, node->redirs, node->redir_count,
                             in_child ? NULL : &rs) != 0) {
                if (!in_child)
                    restore_saved_fds(&rs);
                tsh_strvec_free(&argv_vec);
                return 1;
            }
        }

        tsh_local_saved_t saved_assigns[16];
        int saved_cnt = 0;
        int persist = (is_builtin && builtin_is_special(argv[0]));
        if (node->u.cmd.assign_count > 0)
            save_and_apply_temp_assigns(sh, node->u.cmd.assigns,
                                        node->u.cmd.assign_count,
                                        persist || in_child,
                                        saved_assigns, &saved_cnt);

        int rc;
        if (fn_body)
            rc = exec_function_call(sh, fn_body, argc, argv);
        else if (is_builtin)
            rc = builtin_run(sh, argc, argv, STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO);
        else
            rc = exec_external_direct(sh, argv, argc);

        if (!in_child) {
            restore_temp_assigns(sh, saved_assigns, saved_cnt);
            restore_saved_fds(&rs);
        }
        tsh_strvec_free(&argv_vec);
        return rc;
    }

    /* Fork + execve for external single command in parent shell */
    pid_t pid = fork();
    if (pid < 0) {
        dprintf(STDERR_FILENO, "tsh: fork: %s\n", strerror(errno));
        tsh_strvec_free(&argv_vec);
        return 1;
    }

    if (pid == 0) {
        pid_t me = getpid();
        if (sh->job_control) {
            (void)setpgid(me, me);
            jobs_give_tty(sh, me);
        }
        jobs_reset_child_signals();
        sh->in_subshell = 1;
        sh->interactive = 0;
        sh->job_control = 0;

        for (int i = 0; i < node->u.cmd.assign_count; i++) {
            char *val = NULL;
            if (expand_word_nosplit(sh, node->u.cmd.assigns[i].value, &val, NULL) == 0) {
                var_set(sh, node->u.cmd.assigns[i].name, val ? val : "", 1);
                free(val);
            }
        }

        if (apply_redirs(sh, node->redirs, node->redir_count, NULL) != 0)
            _exit(1);

        int rc = exec_external_direct(sh, argv, argc);
        _exit(rc);
    }

    if (sh->job_control) {
        (void)setpgid(pid, pid);
        jobs_give_tty(sh, pid);
    }

    tsh_job_t *job = jobs_add(sh, pid, &pid, 1, JOB_RUNNING, argv[0]);
    tsh_strvec_free(&argv_vec);
    if (!job) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        jobs_reclaim_tty(sh);
        return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    }
    return jobs_wait_fg(sh, job);
}

static int exec_pipeline_node(tsh_state_t *sh, tsh_node_t *node, int background)
{
    int count = (node->type == NODE_PIPELINE) ? node->u.pipeline.count : 1;
    int negate = (node->type == NODE_PIPELINE) ? node->u.pipeline.negate : 0;
    tsh_node_t **cmds = (node->type == NODE_PIPELINE) ? node->u.pipeline.cmds : &node;

    if (count == 1 && !background && cmds[0]->type == NODE_CMD) {
        int rc = exec_simple_cmd(sh, cmds[0], sh->in_subshell);
        if (negate)
            rc = (rc == 0) ? 1 : 0;
        return rc;
    }

    pid_t pids[TSH_MAX_PIPE_PROCS];
    if (count > TSH_MAX_PIPE_PROCS) {
        dprintf(STDERR_FILENO, "tsh: pipeline exceeds %d commands\n", TSH_MAX_PIPE_PROCS);
        return 1;
    }

    int prev_read = -1;
    pid_t pgid = 0;

    for (int i = 0; i < count; i++) {
        int pfd[2] = { -1, -1 };
        if (i < count - 1) {
            if (pipe(pfd) != 0) {
                dprintf(STDERR_FILENO, "tsh: pipe: %s\n", strerror(errno));
                if (prev_read >= 0)
                    close(prev_read);
                for (int k = 0; k < i; k++) {
                    if (pids[k] > 0)
                        (void)waitpid(pids[k], NULL, 0);
                }
                return 1;
            }
        }

        pid_t pid = fork();
        if (pid < 0) {
            dprintf(STDERR_FILENO, "tsh: fork: %s\n", strerror(errno));
            if (prev_read >= 0)
                close(prev_read);
            if (pfd[0] >= 0) close(pfd[0]);
            if (pfd[1] >= 0) close(pfd[1]);
            for (int k = 0; k < i; k++) {
                if (pids[k] > 0)
                    (void)waitpid(pids[k], NULL, 0);
            }
            return 1;
        }

        if (pid == 0) {
            pid_t me = getpid();
            pid_t target_pgid = (pgid > 0) ? pgid : me;
            (void)setpgid(me, target_pgid);
            if (sh->job_control && !background)
                jobs_give_tty(sh, target_pgid);
            jobs_reset_child_signals();
            sh->in_subshell = 1;
            sh->interactive = 0;
            sh->job_control = 0;

            if (prev_read >= 0) {
                if (prev_read != STDIN_FILENO) {
                    (void)dup2(prev_read, STDIN_FILENO);
                    close(prev_read);
                }
            }
            if (i < count - 1) {
                close(pfd[0]);
                if (pfd[1] != STDOUT_FILENO) {
                    (void)dup2(pfd[1], STDOUT_FILENO);
                    close(pfd[1]);
                }
            }

            int rc = exec_node(sh, cmds[i]);
            int code = sh->exit_requested ? sh->exit_code : rc;
            close(STDOUT_FILENO);
            _exit(code);
        }

        pids[i] = pid;
        if (pgid == 0)
            pgid = pid;
        (void)setpgid(pid, pgid);
        if (sh->job_control && !background && i == 0)
            jobs_give_tty(sh, pgid);

        if (prev_read >= 0)
            close(prev_read);
        if (i < count - 1) {
            close(pfd[1]);
            prev_read = pfd[0];
        } else {
            prev_read = -1;
        }
    }

    const char *label = "pipeline";
    if (cmds[0]->type == NODE_CMD && cmds[0]->u.cmd.word_count > 0)
        label = cmds[0]->u.cmd.words[0];

    tsh_job_t *job = jobs_add(sh, pgid, pids, count, JOB_RUNNING, label);

    if (background) {
        sh->last_bg_pid = pids[count - 1];
        if (sh->interactive && job)
            dprintf(STDERR_FILENO, "[%d] %ld\n", job->id, (long)pgid);
        return negate ? 1 : 0;
    }

    if (!job) {
        int last_rc = 0;
        for (int i = 0; i < count; i++) {
            int st = 0;
            while (waitpid(pids[i], &st, 0) < 0 && errno == EINTR) {}
            if (i == count - 1)
                last_rc = WIFEXITED(st) ? WEXITSTATUS(st) : 1;
        }
        jobs_reclaim_tty(sh);
        return negate ? !last_rc : last_rc;
    }

    int rc = jobs_wait_fg(sh, job);
    if (negate)
        rc = (rc == 0) ? 1 : 0;
    return rc;
}

static int node_is_compound(const tsh_node_t *n)
{
    return (n->type == NODE_SUBSHELL || n->type == NODE_BRACE ||
            n->type == NODE_IF || n->type == NODE_FOR ||
            n->type == NODE_LOOP || n->type == NODE_CASE);
}

int exec_node(tsh_state_t *sh, tsh_node_t *node)
{
    if (!sh || !node)
        return sh ? sh->last_status : 0;

    check_pending_signals(sh);

    if (sh->exit_requested || sh->return_requested ||
        sh->break_count > 0 || sh->continue_count > 0) {
        return sh->last_status;
    }

    int status = 0;

    switch (node->type) {
    case NODE_CMD:
        status = exec_simple_cmd(sh, node, sh->in_subshell);
        sh->last_status = status;
        if (sh->flag_errexit && !sh->suppress_errexit && status != 0) {
            sh->exit_requested = 1;
            sh->exit_code = status;
        }
        break;

    case NODE_PIPELINE:
        status = exec_pipeline_node(sh, node, 0);
        sh->last_status = status;
        if (sh->flag_errexit && !sh->suppress_errexit &&
            !node->u.pipeline.negate && status != 0) {
            sh->exit_requested = 1;
            sh->exit_code = status;
        }
        break;

    case NODE_LIST: {
        int n = node->u.list.count;
        for (int i = 0; i < n; i++) {
            tsh_node_t *item = node->u.list.items[i];
            tsh_list_op_t op = node->u.list.ops[i];

            if (op == LIST_BG) {
                status = exec_pipeline_node(sh, item, 1);
                sh->last_status = status;
                continue;
            }

            if (op == LIST_AND || op == LIST_OR) {
                sh->suppress_errexit++;
                status = exec_node(sh, item);
                sh->suppress_errexit--;
            } else {
                status = exec_node(sh, item);
            }

            if (sh->exit_requested || sh->return_requested ||
                sh->break_count > 0 || sh->continue_count > 0) {
                break;
            }

            if (op == LIST_AND && status != 0) {
                while (i + 1 < n && node->u.list.ops[i] == LIST_AND)
                    i++;
            } else if (op == LIST_OR && status == 0) {
                while (i + 1 < n && node->u.list.ops[i] == LIST_OR)
                    i++;
            }
        }
        break;
    }

    case NODE_SUBSHELL: {
        pid_t pid = fork();
        if (pid < 0) {
            dprintf(STDERR_FILENO, "tsh: fork: %s\n", strerror(errno));
            status = 1;
            sh->last_status = status;
            break;
        }
        if (pid == 0) {
            sh->in_subshell = 1;
            sh->interactive = 0;
            sh->job_control = 0;
            jobs_reset_child_signals();
            if (node->redir_count > 0 &&
                apply_redirs(sh, node->redirs, node->redir_count, NULL) != 0) {
                _exit(1);
            }
            int rc = exec_node(sh, node->u.group.body);
            _exit(sh->exit_requested ? sh->exit_code : rc);
        }
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        status = WIFEXITED(st) ? WEXITSTATUS(st) :
                 (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1);
        sh->last_status = status;
        if (sh->flag_errexit && !sh->suppress_errexit && status != 0) {
            sh->exit_requested = 1;
            sh->exit_code = status;
        }
        break;
    }

    case NODE_BRACE:
    case NODE_IF:
    case NODE_FOR:
    case NODE_LOOP:
    case NODE_CASE: {
        redir_save_t rs;
        rs.count = 0;
        if (node->redir_count > 0 &&
            apply_redirs(sh, node->redirs, node->redir_count, &rs) != 0) {
            restore_saved_fds(&rs);
            sh->last_status = 1;
            return 1;
        }

        if (node->type == NODE_BRACE) {
            status = exec_node(sh, node->u.group.body);
        } else if (node->type == NODE_IF) {
            int taken = 0;
            for (int b = 0; b < node->u.if_stmt.branch_count; b++) {
                sh->suppress_errexit++;
                int c = exec_node(sh, node->u.if_stmt.branches[b].cond);
                sh->suppress_errexit--;
                if (sh->exit_requested || sh->return_requested)
                    break;
                if (c == 0) {
                    status = exec_node(sh, node->u.if_stmt.branches[b].body);
                    taken = 1;
                    break;
                }
            }
            if (!taken && !sh->exit_requested && !sh->return_requested) {
                if (node->u.if_stmt.else_body)
                    status = exec_node(sh, node->u.if_stmt.else_body);
                else
                    status = 0;
            }
        } else if (node->type == NODE_FOR) {
            tsh_strvec_t items;
            tsh_strvec_init(&items);
            if (node->u.for_stmt.has_in) {
                for (int w = 0; w < node->u.for_stmt.word_count; w++) {
                    if (expand_word_to_fields(sh, node->u.for_stmt.words[w], &items, NULL) != 0) {
                        tsh_strvec_free(&items);
                        restore_saved_fds(&rs);
                        return 1;
                    }
                }
            } else {
                for (int p = 0; p < sh->pos_count; p++)
                    tsh_strvec_push(&items, sh->pos_params[p]);
            }

            sh->loop_depth++;
            status = 0;
            for (int w = 0; w < items.count; w++) {
                var_set(sh, node->u.for_stmt.var_name, items.items[w], 0);
                status = exec_node(sh, node->u.for_stmt.body);
                if (sh->exit_requested || sh->return_requested)
                    break;
                if (sh->break_count > 0) {
                    sh->break_count--;
                    break;
                }
                if (sh->continue_count > 0) {
                    sh->continue_count--;
                    if (sh->continue_count > 0)
                        break;
                    continue;
                }
            }
            sh->loop_depth--;
            tsh_strvec_free(&items);
        } else if (node->type == NODE_LOOP) {
            sh->loop_depth++;
            status = 0;
            for (;;) {
                sh->suppress_errexit++;
                int c = exec_node(sh, node->u.loop.cond);
                sh->suppress_errexit--;
                if (sh->exit_requested || sh->return_requested)
                    break;
                int cond_ok = node->u.loop.is_until ? (c != 0) : (c == 0);
                if (!cond_ok)
                    break;

                status = exec_node(sh, node->u.loop.body);
                if (sh->exit_requested || sh->return_requested)
                    break;
                if (sh->break_count > 0) {
                    sh->break_count--;
                    break;
                }
                if (sh->continue_count > 0) {
                    sh->continue_count--;
                    if (sh->continue_count > 0)
                        break;
                    continue;
                }
            }
            sh->loop_depth--;
        } else if (node->type == NODE_CASE) {
            char *word = NULL;
            if (expand_word_nosplit(sh, node->u.case_stmt.word, &word, NULL) != 0) {
                restore_saved_fds(&rs);
                return 1;
            }
            status = 0;
            int matched = 0;
            for (int i = 0; i < node->u.case_stmt.item_count && !matched; i++) {
                tsh_case_item_t *it = &node->u.case_stmt.items[i];
                for (int p = 0; p < it->pattern_count; p++) {
                    char *pat = NULL;
                    uint8_t *pq = NULL;
                    if (expand_pattern_word(sh, it->patterns[p], &pat, &pq) != 0) {
                        free(pat);
                        free(pq);
                        continue;
                    }
                    int ok = tsh_fnmatch(pat, pq, word);
                    free(pat);
                    free(pq);
                    if (ok) {
                        matched = 1;
                        if (it->body)
                            status = exec_node(sh, it->body);
                        break;
                    }
                }
            }
            free(word);
        }

        if (node_is_compound(node))
            restore_saved_fds(&rs);
        sh->last_status = status;
        break;
    }

    case NODE_FUNCDEF:
        func_set(sh, node->u.funcdef.name, node->u.funcdef.body);
        status = 0;
        sh->last_status = 0;
        break;
    }

    g_last_exit_status = sh->last_status;
    g_exit_requested = sh->exit_requested;
    return sh->last_status;
}

int exec_string_state(tsh_state_t *sh, const char *src)
{
    if (!sh || !src)
        return 0;

    tsh_node_t *root = NULL;
    int incomplete = 0;
    int pr = parser_parse_program(src, &root, &incomplete);
    if (pr != 0) {
        dprintf(STDERR_FILENO, "tsh: syntax error%s\n",
                incomplete ? ": unexpected end of input" : "");
        sh->last_status = 2;
        g_last_exit_status = 2;
        return 2;
    }
    if (!root)
        return sh->last_status;

    int rc = exec_node(sh, root);
    parser_node_unref(root);
    return rc;
}

int exec_script_file(tsh_state_t *sh, const char *path, int missing_ok)
{
    if (!sh || !path)
        return 1;

    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        if (missing_ok)
            return 0;
        dprintf(STDERR_FILENO, "tsh: %s: %s\n", path, strerror(errno));
        sh->last_status = 127;
        return 127;
    }

    tsh_sbuf_t buf;
    tsh_sbuf_init(&buf);
    char chunk[1024];

    for (;;) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        tsh_sbuf_push_mem(&buf, chunk, (size_t)n);
    }
    close(fd);

    char *src = tsh_sbuf_take(&buf);
    /* Strip \r from CRLF scripts cleanly */
    size_t w = 0;
    for (size_t r = 0; src[r]; r++) {
        if (src[r] != '\r')
            src[w++] = src[r];
    }
    src[w] = '\0';

    int rc = exec_string_state(sh, src);
    free(src);
    return rc;
}

int exec_command_subst(tsh_state_t *sh, const char *cmd, char **out_buf, int *out_status)
{
    *out_buf = NULL;
    if (out_status)
        *out_status = 0;

    int pfd[2];
    if (pipe(pfd) != 0) {
        dprintf(STDERR_FILENO, "tsh: pipe: %s\n", strerror(errno));
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        dprintf(STDERR_FILENO, "tsh: fork: %s\n", strerror(errno));
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }

    if (pid == 0) {
        close(pfd[0]);
        if (pfd[1] != STDOUT_FILENO) {
            (void)dup2(pfd[1], STDOUT_FILENO);
            close(pfd[1]);
        }
        sh->in_subshell = 1;
        sh->interactive = 0;
        sh->job_control = 0;
        jobs_reset_child_signals();

        int rc = exec_string_state(sh, cmd);
        int code = sh->exit_requested ? sh->exit_code : rc;
        close(STDOUT_FILENO);
        _exit(code);
    }

    close(pfd[1]);
    tsh_sbuf_t out;
    tsh_sbuf_init(&out);
    char rbuf[512];

    int fl = fcntl(pfd[0], F_GETFL);
    if (fl >= 0)
        (void)fcntl(pfd[0], F_SETFL, fl | O_NONBLOCK);

    int st = 0;
    int reaped = 0;
    int eof = 0;
    while (!eof) {
        struct pollfd p = { .fd = pfd[0], .events = POLLIN, .revents = 0 };
        (void)poll(&p, 1, reaped ? 0 : 20);

        for (;;) {
            ssize_t n = read(pfd[0], rbuf, sizeof(rbuf));
            if (n > 0) {
                tsh_sbuf_push_mem(&out, rbuf, (size_t)n);
                continue;
            }
            if (n == 0) {
                eof = 1;
                break;
            }
            if (errno == EINTR)
                continue;
            break;
        }

        if (!reaped) {
            pid_t w = waitpid(pid, &st, WNOHANG);
            if (w == pid)
                reaped = 1;
        } else if (!eof) {
            /* Child is reaped; drain any remaining buffered pipe data. */
            if (fl < 0)
                eof = 1;
            else
                break;
        }
    }
    close(pfd[0]);

    while (!reaped) {
        pid_t w = waitpid(pid, &st, 0);
        if (w == pid || (w < 0 && errno != EINTR))
            reaped = 1;
    }
    if (out_status)
        *out_status = WIFEXITED(st) ? WEXITSTATUS(st) :
                      (WIFSIGNALED(st) ? 128 + WTERMSIG(st) : 1);

    *out_buf = tsh_sbuf_take(&out);
    return 0;
}

void exec_run_exit_trap(tsh_state_t *sh)
{
    if (!sh || sh->in_subshell || !sh->exit_trap)
        return;
    char *act = sh->exit_trap;
    sh->exit_trap = NULL;
    sh->exit_requested = 0;
    int saved = sh->last_status;
    (void)exec_string_state(sh, act);
    sh->last_status = saved;
    free(act);
}

int exec_string(const char *line)
{
    if (!g_tsh)
        return 1;
    return exec_string_state(g_tsh, line);
}

int exec_script(const char *path)
{
    if (!g_tsh)
        return 1;
    return exec_script_file(g_tsh, path, 0);
}

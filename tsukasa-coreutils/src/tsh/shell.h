/*
 * Project Tsukasa - tsh Shell Core Types and State Header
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

#ifndef _TSH_SHELL_H
#define _TSH_SHELL_H

#include <stddef.h>
#include <stdint.h>
#include <signal.h>
#include <termios.h>
#include <sys/types.h>

#define TSH_MAX_JOBS       64
#define TSH_MAX_PIPE_PROCS 32
#define TSH_MAX_FUNCS      64
#define TSH_MAX_ALIASES    64
#define TSH_MAX_TRAPS      32
#define TSH_MAX_SCOPES     32

typedef enum tsh_redir_op {
    REDIR_IN = 0,       /* < file */
    REDIR_OUT,          /* > file */
    REDIR_APPEND,       /* >> file */
    REDIR_DUP_IN,       /* <& fd / <&- */
    REDIR_DUP_OUT,      /* >& fd / >&- */
    REDIR_OUT_BOTH,     /* &> file */
    REDIR_APPEND_BOTH,  /* &>> file */
    REDIR_HEREDOC,      /* << EOF */
    REDIR_HEREDOC_STRIP /* <<- EOF */
} tsh_redir_op_t;

typedef struct tsh_redir {
    int fd;
    tsh_redir_op_t op;
    char *target;
    int heredoc_expand;
} tsh_redir_t;

typedef struct tsh_assign {
    char *name;
    char *value;
} tsh_assign_t;

typedef enum tsh_node_type {
    NODE_CMD = 0,
    NODE_PIPELINE,
    NODE_LIST,
    NODE_SUBSHELL,
    NODE_BRACE,
    NODE_IF,
    NODE_FOR,
    NODE_LOOP,
    NODE_CASE,
    NODE_FUNCDEF
} tsh_node_type_t;

typedef enum tsh_list_op {
    LIST_SEMI = 0,
    LIST_BG,
    LIST_AND,
    LIST_OR
} tsh_list_op_t;

typedef struct tsh_node tsh_node_t;

typedef struct tsh_if_branch {
    tsh_node_t *cond;
    tsh_node_t *body;
} tsh_if_branch_t;

typedef struct tsh_case_item {
    char **patterns;
    int pattern_count;
    tsh_node_t *body;
} tsh_case_item_t;

struct tsh_node {
    tsh_node_type_t type;
    tsh_redir_t *redirs;
    int redir_count;
    int refcount;

    union {
        struct {
            tsh_assign_t *assigns;
            int assign_count;
            char **words;
            int word_count;
        } cmd;
        struct {
            tsh_node_t **cmds;
            int count;
            int negate;
        } pipeline;
        struct {
            tsh_node_t **items;
            tsh_list_op_t *ops;
            int count;
        } list;
        struct {
            tsh_node_t *body;
        } group;
        struct {
            tsh_if_branch_t *branches;
            int branch_count;
            tsh_node_t *else_body;
        } if_stmt;
        struct {
            char *var_name;
            char **words;
            int word_count;
            int has_in;
            tsh_node_t *body;
        } for_stmt;
        struct {
            int is_until;
            tsh_node_t *cond;
            tsh_node_t *body;
        } loop;
        struct {
            char *word;
            tsh_case_item_t *items;
            int item_count;
        } case_stmt;
        struct {
            char *name;
            tsh_node_t *body;
        } funcdef;
    } u;
};

typedef enum tsh_job_state {
    JOB_RUNNING = 0,
    JOB_STOPPED,
    JOB_DONE
} tsh_job_state_t;

typedef struct tsh_job {
    int used;
    int id;
    pid_t pgid;
    pid_t pids[TSH_MAX_PIPE_PROCS];
    int pid_alive[TSH_MAX_PIPE_PROCS];
    int pid_count;
    int last_status;
    tsh_job_state_t state;
    int notified;
    char *cmd_str;
} tsh_job_t;

typedef struct tsh_var {
    char *name;
    char *value;
    int exported;
    int readonly;
} tsh_var_t;

typedef struct tsh_local_saved {
    char *name;
    int existed;
    char *old_value;
    int old_exported;
} tsh_local_saved_t;

typedef struct tsh_scope {
    tsh_local_saved_t *saved;
    int count;
    int cap;
    char **pos_params;
    int pos_count;
} tsh_scope_t;

typedef struct tsh_func {
    char *name;
    tsh_node_t *body;
} tsh_func_t;

typedef struct tsh_alias {
    char *name;
    char *value;
} tsh_alias_t;

typedef struct tsh_state {
    int interactive;
    int job_control;
    int in_subshell;
    int tty_fd;
    int have_termios;
    struct termios orig_termios;
    pid_t shell_pid;
    pid_t shell_pgid;

    int last_status;
    pid_t last_bg_pid;
    int exit_requested;
    int exit_code;

    int flag_errexit;   /* set -e */
    int flag_nounset;   /* set -u */
    int flag_xtrace;    /* set -x */
    int suppress_errexit;

    int loop_depth;
    int break_count;
    int continue_count;
    int func_depth;
    int return_requested;
    int return_code;

    char *arg0;
    char **pos_params;
    int pos_count;

    tsh_var_t *vars;
    int var_count;
    int var_cap;
    char **envp_cache;

    tsh_scope_t scopes[TSH_MAX_SCOPES];
    int scope_depth;

    tsh_func_t funcs[TSH_MAX_FUNCS];
    int func_count;

    tsh_alias_t aliases[TSH_MAX_ALIASES];
    int alias_count;

    char *traps[TSH_MAX_TRAPS];
    char *exit_trap;

    tsh_job_t jobs[TSH_MAX_JOBS];
    int next_job_id;
} tsh_state_t;

extern tsh_state_t *g_tsh;
extern volatile sig_atomic_t g_sigchld_pending;
extern volatile sig_atomic_t g_sigint_pending;

#endif /* _TSH_SHELL_H */

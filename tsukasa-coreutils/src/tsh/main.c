/*
 * Project Tsukasa - tsh Interactive Shell Main Entry Point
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

#include "shell.h"
#include "vars.h"
#include "parser.h"
#include "exec.h"
#include "jobs.h"
#include "history.h"
#include "line_editor.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

tsh_state_t *g_tsh = NULL;
volatile sig_atomic_t g_sigchld_pending = 0;
volatile sig_atomic_t g_sigint_pending = 0;

static void format_prompt(tsh_state_t *sh, char *prompt_buf, size_t buf_size)
{
    char cwd[512];
    if (!getcwd(cwd, sizeof(cwd)))
        strcpy(cwd, "/");

    const char *home = var_get(sh, "HOME");
    if (home && home[0] != '\0' && strcmp(home, "/") != 0) {
        size_t hlen = strlen(home);
        if (strncmp(cwd, home, hlen) == 0 && (cwd[hlen] == '/' || cwd[hlen] == '\0')) {
            snprintf(prompt_buf, buf_size, "tsukasa:~%s$ ", cwd + hlen);
            return;
        }
    }

    snprintf(prompt_buf, buf_size, "tsukasa:%s$ ", cwd);
}

static void load_startup_files(tsh_state_t *sh)
{
    (void)exec_script_file(sh, "/etc/profile", 1);

    const char *home = var_get(sh, "HOME");
    if (home && home[0]) {
        char path[512];
        if (strcmp(home, "/") == 0)
            snprintf(path, sizeof(path), "/.tshrc");
        else
            snprintf(path, sizeof(path), "%s/.tshrc", home);
        (void)exec_script_file(sh, path, 1);

        if (strcmp(home, "/") == 0)
            snprintf(path, sizeof(path), "/.tsh_history");
        else
            snprintf(path, sizeof(path), "%s/.tsh_history", home);
        history_set_file(path);
        history_load();
    }
}

static int run_stdin_script(tsh_state_t *sh)
{
    tsh_sbuf_t buf;
    tsh_sbuf_init(&buf);
    char chunk[1024];

    for (;;) {
        ssize_t n = read(STDIN_FILENO, chunk, sizeof(chunk));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        tsh_sbuf_push_mem(&buf, chunk, (size_t)n);
    }

    char *src = tsh_sbuf_take(&buf);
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

int main(int argc, char *argv[], char *envp[])
{
    tsh_state_t sh;
    vars_init(&sh, envp, (argc > 0 && argv[0]) ? argv[0] : "tsh");
    history_init();
    line_editor_init();

    int opt_cmd = 0;
    const char *cmd_str = NULL;
    int opt_interactive = 0;
    int opt_stdin = 0;
    int arg_idx = 1;

    while (arg_idx < argc && argv[arg_idx][0] == '-' && argv[arg_idx][1] != '\0') {
        if (strcmp(argv[arg_idx], "--") == 0) {
            arg_idx++;
            break;
        }
        if (strcmp(argv[arg_idx], "-h") == 0 || strcmp(argv[arg_idx], "--help") == 0) {
            dprintf(STDOUT_FILENO, "Usage: tsh [-i] [-s] [-c command [arg0 ...]] [script [args ...]]\n");
            vars_cleanup(&sh);
            return 0;
        }
        if (strcmp(argv[arg_idx], "-c") == 0) {
            opt_cmd = 1;
            arg_idx++;
            if (arg_idx >= argc) {
                dprintf(STDERR_FILENO, "tsh: -c: option requires an argument\n");
                vars_cleanup(&sh);
                return 2;
            }
            cmd_str = argv[arg_idx++];
            break;
        }
        for (size_t k = 1; argv[arg_idx][k]; k++) {
            char f = argv[arg_idx][k];
            if (f == 'i') opt_interactive = 1;
            else if (f == 's') opt_stdin = 1;
            else if (f == 'l') opt_interactive = 1;
            else if (f == 'e') sh.flag_errexit = 1;
            else if (f == 'u') sh.flag_nounset = 1;
            else if (f == 'x') sh.flag_xtrace = 1;
        }
        arg_idx++;
    }

    if (opt_cmd) {
        if (arg_idx < argc) {
            free(sh.arg0);
            sh.arg0 = tsh_strdup(argv[arg_idx++]);
        }
        if (arg_idx < argc)
            var_set_positional(&sh, argv + arg_idx, argc - arg_idx);
        int status = exec_string_state(&sh, cmd_str);
        exec_run_exit_trap(&sh);
        int final_rc = sh.exit_requested ? sh.exit_code : status;
        vars_cleanup(&sh);
        return final_rc;
    }

    if (!opt_stdin && arg_idx < argc) {
        const char *script_path = argv[arg_idx++];
        free(sh.arg0);
        sh.arg0 = tsh_strdup(script_path);
        if (arg_idx < argc)
            var_set_positional(&sh, argv + arg_idx, argc - arg_idx);
        int status = exec_script_file(&sh, script_path, 0);
        exec_run_exit_trap(&sh);
        int final_rc = sh.exit_requested ? sh.exit_code : status;
        vars_cleanup(&sh);
        return final_rc;
    }

    if (opt_stdin && !opt_interactive) {
        if (arg_idx < argc)
            var_set_positional(&sh, argv + arg_idx, argc - arg_idx);
        int status = run_stdin_script(&sh);
        exec_run_exit_trap(&sh);
        int final_rc = sh.exit_requested ? sh.exit_code : status;
        vars_cleanup(&sh);
        return final_rc;
    }

    sh.interactive = 1;
    jobs_init(&sh);
    load_startup_files(&sh);

    char prompt[576];
    char line_buf[TSH_HISTORY_LINE_MAX];
    tsh_sbuf_t accum;
    tsh_sbuf_init(&accum);
    int cont = 0;

    while (!sh.exit_requested) {
        jobs_reap(&sh, 1);

        if (cont)
            snprintf(prompt, sizeof(prompt), "> ");
        else
            format_prompt(&sh, prompt, sizeof(prompt));

        int len = line_editor_readline_state(&sh, prompt, line_buf, sizeof(line_buf));
        if (len < 0) {
            if (cont) {
                dprintf(STDERR_FILENO, "\ntsh: syntax error: unexpected end of file\n");
                tsh_sbuf_free(&accum);
                sh.last_status = 2;
            }
            write(STDOUT_FILENO, "\nexit\n", 6);
            break;
        }

        if (len == 0 && line_buf[0] == '\0') {
            if (cont) {
                tsh_sbuf_push_char(&accum, '\n');
            }
            continue;
        }

        if (cont)
            tsh_sbuf_push_char(&accum, '\n');
        tsh_sbuf_push_str(&accum, line_buf);

        tsh_node_t *root = NULL;
        int incomplete = 0;
        int pr = parser_parse_program(accum.data ? accum.data : "", &root, &incomplete);
        if (pr == 1 && incomplete) {
            cont = 1;
            continue;
        }

        cont = 0;
        char *full_cmd = tsh_sbuf_take(&accum);
        if (full_cmd[0])
            history_add(full_cmd);
        free(full_cmd);

        if (pr < 0) {
            dprintf(STDERR_FILENO, "tsh: syntax error\n");
            sh.last_status = 2;
            continue;
        }

        if (root) {
            (void)exec_node(&sh, root);
            parser_node_unref(root);
        }
    }

    tsh_sbuf_free(&accum);
    exec_run_exit_trap(&sh);
    if (isatty(STDIN_FILENO))
        history_save();
    int exit_status = sh.exit_requested ? sh.exit_code : sh.last_status;
    jobs_cleanup(&sh);
    vars_cleanup(&sh);
    return exit_status;
}

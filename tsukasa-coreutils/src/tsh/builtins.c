/*
 * Project Tsukasa - tsh Built-in Commands Implementation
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

#include "builtins.h"
#include "exec.h"
#include "jobs.h"
#include "history.h"
#include "util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <ctype.h>
#include <sys/stat.h>

static const char * const g_builtin_list[] = {
    ":", ".", "[", "alias", "bg", "break", "cd", "clear", "continue",
    "echo", "eval", "exec", "exit", "export", "false", "fg", "help",
    "history", "jobs", "local", "printf", "pwd", "read", "return",
    "set", "shift", "source", "sync", "test", "trap", "true", "type",
    "umask", "unalias", "unset", "wait", "which", NULL
};

const char * const *builtin_names(void)
{
    return g_builtin_list;
}

int builtin_lookup(const char *name)
{
    if (!name)
        return 0;
    for (int i = 0; g_builtin_list[i]; i++) {
        if (strcmp(name, g_builtin_list[i]) == 0)
            return 1;
    }
    return 0;
}

int builtin_is_special(const char *name)
{
    if (!name)
        return 0;
    return (strcmp(name, ":") == 0 ||
            strcmp(name, ".") == 0 ||
            strcmp(name, "source") == 0 ||
            strcmp(name, "break") == 0 ||
            strcmp(name, "continue") == 0 ||
            strcmp(name, "eval") == 0 ||
            strcmp(name, "exec") == 0 ||
            strcmp(name, "exit") == 0 ||
            strcmp(name, "export") == 0 ||
            strcmp(name, "return") == 0 ||
            strcmp(name, "set") == 0 ||
            strcmp(name, "shift") == 0 ||
            strcmp(name, "trap") == 0 ||
            strcmp(name, "unset") == 0);
}

static void write_all_fd(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, buf + off, len - off);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (w == 0)
            break;
        off += (size_t)w;
    }
}

static int builtin_cd(tsh_state_t *sh, int argc, char **argv, int out_fd, int err_fd)
{
    const char *target = NULL;
    int print_dir = 0;
    int idx = 1;

    while (idx < argc && argv[idx][0] == '-' && argv[idx][1] != '\0') {
        if (strcmp(argv[idx], "--") == 0) {
            idx++;
            break;
        }
        if (strcmp(argv[idx], "-L") == 0 || strcmp(argv[idx], "-P") == 0) {
            idx++;
        } else {
            break;
        }
    }

    if (idx >= argc) {
        target = var_get(sh, "HOME");
        if (!target || target[0] == '\0')
            target = "/";
    } else if (strcmp(argv[idx], "-") == 0) {
        target = var_get(sh, "OLDPWD");
        if (!target || target[0] == '\0') {
            dprintf(err_fd, "tsh: cd: OLDPWD not set\n");
            return 1;
        }
        print_dir = 1;
    } else {
        target = argv[idx];
    }

    char oldcwd[1024];
    if (!getcwd(oldcwd, sizeof(oldcwd))) {
        const char *pwd = var_get(sh, "PWD");
        if (pwd) {
            strncpy(oldcwd, pwd, sizeof(oldcwd) - 1);
            oldcwd[sizeof(oldcwd) - 1] = '\0';
        } else {
            oldcwd[0] = '\0';
        }
    }

    if (chdir(target) != 0) {
        dprintf(err_fd, "tsh: cd: %s: %s\n", target, strerror(errno));
        return 1;
    }

    if (oldcwd[0])
        var_set(sh, "OLDPWD", oldcwd, 1);

    char newcwd[1024];
    if (getcwd(newcwd, sizeof(newcwd))) {
        var_set(sh, "PWD", newcwd, 1);
        if (print_dir)
            dprintf(out_fd, "%s\n", newcwd);
    }
    return 0;
}

static int builtin_pwd(tsh_state_t *sh, int out_fd, int err_fd)
{
    (void)sh;
    char cwd[1024];
    if (getcwd(cwd, sizeof(cwd))) {
        dprintf(out_fd, "%s\n", cwd);
        return 0;
    }
    dprintf(err_fd, "tsh: pwd: %s\n", strerror(errno));
    return 1;
}

static int parse_escape_seq(const char *s, size_t *pos, char *out, int *stop_flag)
{
    size_t i = *pos;
    if (s[i] != '\\' || !s[i + 1])
        return 0;
    i++;
    char c = s[i++];
    switch (c) {
    case 'a': *out = '\a'; break;
    case 'b': *out = '\b'; break;
    case 'c': if (stop_flag) *stop_flag = 1; *pos = i; return 2;
    case 'e': *out = '\x1b'; break;
    case 'f': *out = '\f'; break;
    case 'n': *out = '\n'; break;
    case 'r': *out = '\r'; break;
    case 't': *out = '\t'; break;
    case 'v': *out = '\v'; break;
    case '\\': *out = '\\'; break;
    case '0': {
        unsigned int v = 0;
        for (int k = 0; k < 3 && s[i] >= '0' && s[i] <= '7'; k++)
            v = (v << 3) | (unsigned int)(s[i++] - '0');
        *out = (char)v;
        break;
    }
    case 'x': {
        unsigned int v = 0;
        int got = 0;
        for (int k = 0; k < 2 && isxdigit((unsigned char)s[i]); k++) {
            char h = s[i++];
            v <<= 4;
            if (h >= '0' && h <= '9') v |= (unsigned int)(h - '0');
            else if (h >= 'a' && h <= 'f') v |= (unsigned int)(h - 'a' + 10);
            else v |= (unsigned int)(h - 'A' + 10);
            got = 1;
        }
        if (!got) {
            *out = 'x';
            *pos = i;
            return 1;
        }
        *out = (char)v;
        break;
    }
    default:
        *pos = *pos + 1;
        *out = '\\';
        return 1;
    }
    *pos = i;
    return 1;
}

static int builtin_echo(int argc, char **argv, int out_fd)
{
    int newline = 1;
    int escapes = 0;
    int start = 1;

    while (start < argc && argv[start][0] == '-' && argv[start][1] != '\0') {
        const char *p = argv[start] + 1;
        int valid = 1;
        while (*p) {
            if (*p != 'n' && *p != 'e' && *p != 'E') {
                valid = 0;
                break;
            }
            p++;
        }
        if (!valid)
            break;
        p = argv[start] + 1;
        while (*p) {
            if (*p == 'n') newline = 0;
            else if (*p == 'e') escapes = 1;
            else if (*p == 'E') escapes = 0;
            p++;
        }
        start++;
    }

    tsh_sbuf_t sb;
    tsh_sbuf_init(&sb);
    int stop = 0;

    for (int i = start; i < argc && !stop; i++) {
        if (i > start)
            tsh_sbuf_push_char(&sb, ' ');
        if (!escapes) {
            tsh_sbuf_push_str(&sb, argv[i]);
        } else {
            const char *s = argv[i];
            size_t j = 0;
            while (s[j] && !stop) {
                if (s[j] == '\\' && s[j + 1]) {
                    char ch = 0;
                    int rc = parse_escape_seq(s, &j, &ch, &stop);
                    if (rc == 2)
                        break;
                    if (rc == 1) {
                        tsh_sbuf_push_char(&sb, ch);
                        continue;
                    }
                }
                tsh_sbuf_push_char(&sb, s[j++]);
            }
        }
    }

    if (newline && !stop)
        tsh_sbuf_push_char(&sb, '\n');

    if (sb.len > 0)
        write_all_fd(out_fd, sb.data, sb.len);
    tsh_sbuf_free(&sb);
    return 0;
}

static int builtin_printf(int argc, char **argv, int out_fd, int err_fd)
{
    if (argc <= 1) {
        dprintf(err_fd, "tsh: printf: usage: printf format [arguments]\n");
        return 1;
    }

    const char *fmt = argv[1];
    int arg_idx = 2;
    tsh_sbuf_t out;
    tsh_sbuf_init(&out);

    do {
        int start_arg = arg_idx;
        for (size_t i = 0; fmt[i]; ) {
            if (fmt[i] == '\\' && fmt[i + 1]) {
                char ch = 0;
                int stop = 0;
                int rc = parse_escape_seq(fmt, &i, &ch, &stop);
                if (rc == 2)
                    goto done;
                if (rc == 1) {
                    tsh_sbuf_push_char(&out, ch);
                    continue;
                }
            }

            if (fmt[i] != '%') {
                tsh_sbuf_push_char(&out, fmt[i++]);
                continue;
            }

            i++;
            if (fmt[i] == '%') {
                tsh_sbuf_push_char(&out, '%');
                i++;
                continue;
            }

            char spec[32];
            size_t si = 0;
            spec[si++] = '%';
            while (fmt[i] && (fmt[i] == '-' || fmt[i] == '+' || fmt[i] == ' ' ||
                               fmt[i] == '0' || fmt[i] == '#')) {
                if (si + 4 < sizeof(spec))
                    spec[si++] = fmt[i];
                i++;
            }
            while (fmt[i] && isdigit((unsigned char)fmt[i])) {
                if (si + 4 < sizeof(spec))
                    spec[si++] = fmt[i];
                i++;
            }
            if (fmt[i] == '.') {
                if (si + 4 < sizeof(spec))
                    spec[si++] = fmt[i];
                i++;
                while (fmt[i] && isdigit((unsigned char)fmt[i])) {
                    if (si + 4 < sizeof(spec))
                        spec[si++] = fmt[i];
                    i++;
                }
            }

            char conv = fmt[i];
            if (!conv)
                break;
            i++;

            const char *arg = (arg_idx < argc) ? argv[arg_idx++] : "";
            char tmp[256];

            if (conv == 's') {
                spec[si++] = 's';
                spec[si] = '\0';
                char dyn[1024];
                int n = snprintf(dyn, sizeof(dyn), spec, arg);
                if (n > 0)
                    tsh_sbuf_push_mem(&out, dyn, (size_t)n < sizeof(dyn) ? (size_t)n : sizeof(dyn) - 1);
            } else if (conv == 'c') {
                tsh_sbuf_push_char(&out, arg[0]);
            } else if (conv == 'd' || conv == 'i') {
                spec[si++] = 'l';
                spec[si++] = 'l';
                spec[si++] = conv;
                spec[si] = '\0';
                long long v = arg[0] ? strtoll(arg, NULL, 0) : 0;
                snprintf(tmp, sizeof(tmp), spec, v);
                tsh_sbuf_push_str(&out, tmp);
            } else if (conv == 'u' || conv == 'x' || conv == 'X' || conv == 'o') {
                spec[si++] = 'l';
                spec[si++] = 'l';
                spec[si++] = conv;
                spec[si] = '\0';
                unsigned long long v = arg[0] ? strtoull(arg, NULL, 0) : 0ULL;
                snprintf(tmp, sizeof(tmp), spec, v);
                tsh_sbuf_push_str(&out, tmp);
            } else {
                tsh_sbuf_push_char(&out, '%');
                tsh_sbuf_push_char(&out, conv);
            }
        }
        if (arg_idx == start_arg)
            break;
    } while (arg_idx < argc);

done:
    if (out.len > 0)
        write_all_fd(out_fd, out.data, out.len);
    tsh_sbuf_free(&out);
    return 0;
}

static int builtin_export(tsh_state_t *sh, int argc, char **argv, int out_fd, int err_fd)
{
    int unexport = 0;
    int idx = 1;

    while (idx < argc && argv[idx][0] == '-' && argv[idx][1] != '\0') {
        if (strcmp(argv[idx], "-p") == 0) {
            idx++;
        } else if (strcmp(argv[idx], "-n") == 0) {
            unexport = 1;
            idx++;
        } else if (strcmp(argv[idx], "--") == 0) {
            idx++;
            break;
        } else {
            break;
        }
    }

    if (idx >= argc) {
        for (int i = 0; i < sh->var_count; i++) {
            if (sh->vars[i].exported)
                dprintf(out_fd, "export %s=\"%s\"\n", sh->vars[i].name, sh->vars[i].value);
        }
        return 0;
    }

    int rc = 0;
    for (int i = idx; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) {
            char *name = tsh_strndup(argv[i], (size_t)(eq - argv[i]));
            if (!name || !tsh_is_valid_name(name)) {
                dprintf(err_fd, "tsh: export: `%s': not a valid identifier\n", argv[i]);
                free(name);
                rc = 1;
                continue;
            }
            var_set(sh, name, eq + 1, unexport ? 0 : 1);
            free(name);
        } else {
            if (!tsh_is_valid_name(argv[i])) {
                dprintf(err_fd, "tsh: export: `%s': not a valid identifier\n", argv[i]);
                rc = 1;
                continue;
            }
            if (unexport) {
                const char *cur = var_get(sh, argv[i]);
                if (cur) {
                    char *dup = tsh_strdup(cur);
                    var_unset(sh, argv[i]);
                    var_set(sh, argv[i], dup ? dup : "", 0);
                    free(dup);
                }
            } else {
                var_export(sh, argv[i]);
            }
        }
    }
    return rc;
}

static int builtin_unset(tsh_state_t *sh, int argc, char **argv)
{
    int unset_func = 0;
    int idx = 1;
    while (idx < argc && argv[idx][0] == '-' && argv[idx][1] != '\0') {
        if (strcmp(argv[idx], "-f") == 0) {
            unset_func = 1;
            idx++;
        } else if (strcmp(argv[idx], "-v") == 0) {
            unset_func = 0;
            idx++;
        } else if (strcmp(argv[idx], "--") == 0) {
            idx++;
            break;
        } else {
            break;
        }
    }

    for (int i = idx; i < argc; i++) {
        if (unset_func)
            func_unset(sh, argv[i]);
        else
            var_unset(sh, argv[i]);
    }
    return 0;
}

static int builtin_local(tsh_state_t *sh, int argc, char **argv, int err_fd)
{
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) {
            char *name = tsh_strndup(argv[i], (size_t)(eq - argv[i]));
            if (!name || !tsh_is_valid_name(name)) {
                dprintf(err_fd, "tsh: local: `%s': not a valid identifier\n", argv[i]);
                free(name);
                rc = 1;
                continue;
            }
            var_make_local(sh, name, eq + 1, 1);
            free(name);
        } else {
            if (!tsh_is_valid_name(argv[i])) {
                dprintf(err_fd, "tsh: local: `%s': not a valid identifier\n", argv[i]);
                rc = 1;
                continue;
            }
            var_make_local(sh, argv[i], NULL, 0);
        }
    }
    return rc;
}

static int builtin_set(tsh_state_t *sh, int argc, char **argv, int out_fd, int err_fd)
{
    if (argc <= 1) {
        for (int i = 0; i < sh->var_count; i++)
            dprintf(out_fd, "%s=%s\n", sh->vars[i].name, sh->vars[i].value);
        return 0;
    }

    int idx = 1;
    int saw_dashdash = 0;

    while (idx < argc) {
        const char *arg = argv[idx];
        if (strcmp(arg, "--") == 0) {
            saw_dashdash = 1;
            idx++;
            break;
        }
        if (strcmp(arg, "-") == 0) {
            idx++;
            break;
        }
        if (arg[0] != '-' && arg[0] != '+')
            break;

        int enable = (arg[0] == '-');
        if (strcmp(arg + 1, "o") == 0) {
            if (idx + 1 >= argc) {
                dprintf(out_fd, "errexit\t\t%s\n", sh->flag_errexit ? "on" : "off");
                dprintf(out_fd, "nounset\t\t%s\n", sh->flag_nounset ? "on" : "off");
                dprintf(out_fd, "xtrace\t\t%s\n", sh->flag_xtrace ? "on" : "off");
                return 0;
            }
            const char *opt = argv[++idx];
            if (strcmp(opt, "errexit") == 0) sh->flag_errexit = enable;
            else if (strcmp(opt, "nounset") == 0) sh->flag_nounset = enable;
            else if (strcmp(opt, "xtrace") == 0) sh->flag_xtrace = enable;
            else {
                dprintf(err_fd, "tsh: set: %s: invalid option name\n", opt);
                return 1;
            }
            idx++;
            continue;
        }

        for (size_t k = 1; arg[k]; k++) {
            if (arg[k] == 'e') sh->flag_errexit = enable;
            else if (arg[k] == 'u') sh->flag_nounset = enable;
            else if (arg[k] == 'x') sh->flag_xtrace = enable;
            else {
                dprintf(err_fd, "tsh: set: -%c: invalid option\n", arg[k]);
                return 1;
            }
        }
        idx++;
    }

    if (saw_dashdash || idx < argc)
        var_set_positional(sh, argv + idx, argc - idx);
    return 0;
}

static int builtin_shift(tsh_state_t *sh, int argc, char **argv, int err_fd)
{
    int n = 1;
    if (argc > 1) {
        n = atoi(argv[1]);
        if (n < 0) {
            dprintf(err_fd, "tsh: shift: %s: shift count out of range\n", argv[1]);
            return 1;
        }
    }
    if (var_shift_positional(sh, n) != 0) {
        dprintf(err_fd, "tsh: shift: shift count out of range\n");
        return 1;
    }
    return 0;
}

static int builtin_read(tsh_state_t *sh, int argc, char **argv, int in_fd, int err_fd)
{
    int raw = 0;
    const char *prompt = NULL;
    int idx = 1;

    while (idx < argc && argv[idx][0] == '-' && argv[idx][1] != '\0') {
        if (strcmp(argv[idx], "-r") == 0) {
            raw = 1;
            idx++;
        } else if (strcmp(argv[idx], "-p") == 0 && idx + 1 < argc) {
            prompt = argv[++idx];
            idx++;
        } else if (strcmp(argv[idx], "--") == 0) {
            idx++;
            break;
        } else {
            break;
        }
    }

    if (prompt && isatty(in_fd))
        write_all_fd(err_fd, prompt, strlen(prompt));

    tsh_sbuf_t line;
    tsh_sbuf_init(&line);
    int eof = 0;

    for (;;) {
        char ch = 0;
        ssize_t n = read(in_fd, &ch, 1);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            eof = 1;
            break;
        }
        if (n == 0) {
            eof = 1;
            break;
        }
        if (ch == '\r')
            continue;
        if (!raw && ch == '\\') {
            char nx = 0;
            ssize_t n2 = read(in_fd, &nx, 1);
            if (n2 <= 0) {
                eof = (n2 == 0);
                break;
            }
            if (nx == '\n')
                continue;
            tsh_sbuf_push_char(&line, nx);
            continue;
        }
        if (ch == '\n')
            break;
        tsh_sbuf_push_char(&line, ch);
    }

    const char *ifs = var_get(sh, "IFS");
    if (!ifs)
        ifs = " \t\n";

    char *text = tsh_sbuf_take(&line);
    int nvars = argc - idx;
    if (nvars <= 0) {
        var_set(sh, "REPLY", text, 0);
        free(text);
        return eof ? 1 : 0;
    }

    const char *p = text;
    while (*p && strchr(ifs, *p) && (*p == ' ' || *p == '\t'))
        p++;

    for (int v = 0; v < nvars; v++) {
        const char *vname = argv[idx + v];
        if (v == nvars - 1) {
            size_t len = strlen(p);
            while (len > 0 && strchr(ifs, p[len - 1]) &&
                   (p[len - 1] == ' ' || p[len - 1] == '\t')) {
                len--;
            }
            char *val = tsh_strndup(p, len);
            var_set(sh, vname, val ? val : "", 0);
            free(val);
            p += len;
        } else {
            const char *start = p;
            while (*p && !strchr(ifs, *p))
                p++;
            char *val = tsh_strndup(start, (size_t)(p - start));
            var_set(sh, vname, val ? val : "", 0);
            free(val);
            while (*p && strchr(ifs, *p) && (*p == ' ' || *p == '\t'))
                p++;
            if (*p && strchr(ifs, *p))
                p++;
            while (*p && strchr(ifs, *p) && (*p == ' ' || *p == '\t'))
                p++;
        }
    }

    free(text);
    return eof ? 1 : 0;
}

static void trap_int_handler(int sig)
{
    (void)sig;
    g_sigint_pending = 1;
}

static int builtin_trap(tsh_state_t *sh, int argc, char **argv, int out_fd, int err_fd)
{
    if (argc <= 1) {
        if (sh->exit_trap)
            dprintf(out_fd, "trap -- '%s' EXIT\n", sh->exit_trap);
        for (int i = 1; i < TSH_MAX_TRAPS; i++) {
            if (sh->traps[i])
                dprintf(out_fd, "trap -- '%s' %s\n", sh->traps[i], trap_signal_name(i));
        }
        return 0;
    }

    int idx = 1;
    if (strcmp(argv[idx], "--") == 0)
        idx++;
    if (idx >= argc)
        return 0;

    const char *action = argv[idx++];
    int reset = (strcmp(action, "-") == 0);
    if (idx >= argc)
        return 0;

    for (int i = idx; i < argc; i++) {
        int sig = trap_parse_signal(argv[i]);
        if (sig < 0) {
            dprintf(err_fd, "tsh: trap: %s: invalid signal specification\n", argv[i]);
            return 1;
        }
        trap_set(sh, sig, reset ? NULL : action);
        if (sig > 0 && !sh->in_subshell) {
            struct sigaction sa;
            memset(&sa, 0, sizeof(sa));
            sigemptyset(&sa.sa_mask);
            if (reset) {
                sa.sa_handler = (sh->interactive && (sig == SIGINT || sig == SIGTSTP))
                                ? SIG_IGN : SIG_DFL;
            } else if (action[0] == '\0') {
                sa.sa_handler = SIG_IGN;
            } else if (sig == SIGINT) {
                sa.sa_handler = trap_int_handler;
            }
            (void)sigaction(sig, &sa, NULL);
        }
    }
    return 0;
}

static int builtin_umask(int argc, char **argv, int out_fd, int err_fd)
{
    if (argc <= 1) {
        mode_t cur = umask(0);
        umask(cur);
        dprintf(out_fd, "%04o\n", (unsigned)cur);
        return 0;
    }

    char *endp = NULL;
    unsigned long val = strtoul(argv[1], &endp, 8);
    if (!argv[1][0] || (endp && *endp != '\0') || val > 0777UL) {
        dprintf(err_fd, "tsh: umask: %s: octal number out of range\n", argv[1]);
        return 1;
    }
    umask((mode_t)val);
    return 0;
}

static int builtin_source(tsh_state_t *sh, int argc, char **argv, int err_fd)
{
    if (argc <= 1) {
        dprintf(err_fd, "tsh: %s: filename argument required\n", argv[0]);
        return 2;
    }

    char **saved_pos = NULL;
    int saved_count = 0;
    int swapped = 0;
    if (argc > 2) {
        saved_pos = sh->pos_params;
        saved_count = sh->pos_count;
        sh->pos_params = NULL;
        sh->pos_count = 0;
        var_set_positional(sh, argv + 2, argc - 2);
        swapped = 1;
    }

    int rc = exec_script_file(sh, argv[1], 1);

    if (swapped) {
        for (int i = 0; i < sh->pos_count; i++)
            free(sh->pos_params[i]);
        free(sh->pos_params);
        sh->pos_params = saved_pos;
        sh->pos_count = saved_count;
    }

    return rc;
}

static int builtin_eval(tsh_state_t *sh, int argc, char **argv)
{
    if (argc <= 1)
        return 0;
    tsh_sbuf_t sb;
    tsh_sbuf_init(&sb);
    for (int i = 1; i < argc; i++) {
        if (i > 1)
            tsh_sbuf_push_char(&sb, ' ');
        tsh_sbuf_push_str(&sb, argv[i]);
    }
    char *cmd = tsh_sbuf_take(&sb);
    int rc = exec_string_state(sh, cmd);
    free(cmd);
    return rc;
}

static int builtin_exec(tsh_state_t *sh, int argc, char **argv, int err_fd)
{
    if (argc <= 1)
        return 0;

    char *resolved = exec_resolve_path(sh, argv[1]);
    if (!resolved) {
        dprintf(err_fd, "tsh: exec: %s: command not found\n", argv[1]);
        return 127;
    }
    execve(resolved, argv + 1, vars_build_envp(sh));
    dprintf(err_fd, "tsh: exec: %s: %s\n", resolved, strerror(errno));
    free(resolved);
    return 126;
}

/* ---- POSIX test / [ evaluator ---- */

typedef struct test_ctx {
    int argc;
    char **argv;
    int pos;
    int err;
} test_ctx_t;

static int test_or(test_ctx_t *tc);

static int is_num_str(const char *s, long long *out)
{
    if (!s || !s[0])
        return 0;
    char *endp = NULL;
    long long v = strtoll(s, &endp, 10);
    if (endp == s || *endp != '\0')
        return 0;
    *out = v;
    return 1;
}

static int test_primary(test_ctx_t *tc)
{
    if (tc->pos >= tc->argc) {
        tc->err = 1;
        return 0;
    }

    const char *a = tc->argv[tc->pos];
    if (strcmp(a, "!") == 0) {
        tc->pos++;
        return !test_primary(tc);
    }

    if (strcmp(a, "(") == 0) {
        tc->pos++;
        int v = test_or(tc);
        if (tc->pos >= tc->argc || strcmp(tc->argv[tc->pos], ")") != 0) {
            tc->err = 1;
            return 0;
        }
        tc->pos++;
        return v;
    }

    /* Check binary operator first if at least 3 tokens remain and second is binary op */
    if (tc->pos + 2 < tc->argc) {
        const char *op = tc->argv[tc->pos + 1];
        const char *b = tc->argv[tc->pos + 2];
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0) {
            tc->pos += 3;
            return strcmp(a, b) == 0;
        }
        if (strcmp(op, "!=") == 0) {
            tc->pos += 3;
            return strcmp(a, b) != 0;
        }
        if (strcmp(op, "-eq") == 0 || strcmp(op, "-ne") == 0 ||
            strcmp(op, "-lt") == 0 || strcmp(op, "-le") == 0 ||
            strcmp(op, "-gt") == 0 || strcmp(op, "-ge") == 0) {
            long long n1 = 0, n2 = 0;
            if (!is_num_str(a, &n1) || !is_num_str(b, &n2)) {
                tc->err = 1;
                return 0;
            }
            tc->pos += 3;
            if (strcmp(op, "-eq") == 0) return n1 == n2;
            if (strcmp(op, "-ne") == 0) return n1 != n2;
            if (strcmp(op, "-lt") == 0) return n1 < n2;
            if (strcmp(op, "-le") == 0) return n1 <= n2;
            if (strcmp(op, "-gt") == 0) return n1 > n2;
            return n1 >= n2;
        }
    }

    /* Unary file/string operators */
    if (tc->pos + 1 < tc->argc && a[0] == '-' && a[1] != '\0' && a[2] == '\0') {
        const char *arg = tc->argv[tc->pos + 1];
        struct stat st;
        switch (a[1]) {
        case 'z': tc->pos += 2; return arg[0] == '\0';
        case 'n': tc->pos += 2; return arg[0] != '\0';
        case 'e': tc->pos += 2; return stat(arg, &st) == 0;
        case 'f': tc->pos += 2; return stat(arg, &st) == 0 && S_ISREG(st.st_mode);
        case 'd': tc->pos += 2; return stat(arg, &st) == 0 && S_ISDIR(st.st_mode);
        case 'L':
        case 'h': tc->pos += 2; return lstat(arg, &st) == 0 && S_ISLNK(st.st_mode);
        case 's': tc->pos += 2; return stat(arg, &st) == 0 && st.st_size > 0;
        case 'r': tc->pos += 2; return access(arg, R_OK) == 0;
        case 'w': tc->pos += 2; return access(arg, W_OK) == 0;
        case 'x': tc->pos += 2; return access(arg, X_OK) == 0;
        case 'c': tc->pos += 2; return stat(arg, &st) == 0 && S_ISCHR(st.st_mode);
        case 'b': tc->pos += 2; return stat(arg, &st) == 0 && S_ISBLK(st.st_mode);
        case 'p': tc->pos += 2; return stat(arg, &st) == 0 && S_ISFIFO(st.st_mode);
        case 'S': tc->pos += 2; return stat(arg, &st) == 0 && S_ISSOCK(st.st_mode);
        case 't': tc->pos += 2; return isatty(atoi(arg));
        default: break;
        }
    }

    tc->pos++;
    return a[0] != '\0';
}

static int test_and(test_ctx_t *tc)
{
    int v = test_primary(tc);
    while (!tc->err && tc->pos < tc->argc && strcmp(tc->argv[tc->pos], "-a") == 0) {
        tc->pos++;
        int rhs = test_primary(tc);
        v = v && rhs;
    }
    return v;
}

static int test_or(test_ctx_t *tc)
{
    int v = test_and(tc);
    while (!tc->err && tc->pos < tc->argc && strcmp(tc->argv[tc->pos], "-o") == 0) {
        tc->pos++;
        int rhs = test_and(tc);
        v = v || rhs;
    }
    return v;
}

static int builtin_test(int argc, char **argv, int err_fd)
{
    int is_bracket = (strcmp(argv[0], "[") == 0);
    int end_argc = argc;
    if (is_bracket) {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0) {
            dprintf(err_fd, "tsh: [: missing `]'\n");
            return 2;
        }
        end_argc = argc - 1;
    }

    if (end_argc <= 1)
        return 1;

    test_ctx_t tc;
    tc.argc = end_argc;
    tc.argv = argv;
    tc.pos = 1;
    tc.err = 0;

    int res = test_or(&tc);
    if (tc.err || tc.pos != end_argc) {
        dprintf(err_fd, "tsh: %s: syntax error\n", argv[0]);
        return 2;
    }
    return res ? 0 : 1;
}

static int builtin_type_which(tsh_state_t *sh, int argc, char **argv,
                              int is_which, int out_fd, int err_fd)
{
    if (argc <= 1)
        return is_which ? 1 : 0;

    int rc = 0;
    for (int i = 1; i < argc; i++) {
        const char *name = argv[i];
        const char *al = alias_get(sh, name);
        if (!is_which && al) {
            dprintf(out_fd, "%s is aliased to `%s'\n", name, al);
            continue;
        }
        if (!is_which && func_get(sh, name)) {
            dprintf(out_fd, "%s is a function\n", name);
            continue;
        }
        if (builtin_lookup(name)) {
            if (is_which)
                dprintf(out_fd, "%s: shell built-in command\n", name);
            else
                dprintf(out_fd, "%s is a shell builtin\n", name);
            continue;
        }
        char *path = exec_resolve_path(sh, name);
        if (path) {
            if (is_which)
                dprintf(out_fd, "%s\n", path);
            else
                dprintf(out_fd, "%s is %s\n", name, path);
            free(path);
        } else {
            if (!is_which)
                dprintf(err_fd, "tsh: type: %s: not found\n", name);
            rc = 1;
        }
    }
    return rc;
}

static int builtin_alias(tsh_state_t *sh, int argc, char **argv, int out_fd, int err_fd)
{
    if (argc <= 1) {
        for (int i = 0; i < sh->alias_count; i++)
            dprintf(out_fd, "alias %s='%s'\n", sh->aliases[i].name, sh->aliases[i].value);
        return 0;
    }

    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) {
            char *name = tsh_strndup(argv[i], (size_t)(eq - argv[i]));
            alias_set(sh, name, eq + 1);
            free(name);
        } else {
            const char *val = alias_get(sh, argv[i]);
            if (val) {
                dprintf(out_fd, "alias %s='%s'\n", argv[i], val);
            } else {
                dprintf(err_fd, "tsh: alias: %s: not found\n", argv[i]);
                rc = 1;
            }
        }
    }
    return rc;
}

static int builtin_unalias(tsh_state_t *sh, int argc, char **argv, int err_fd)
{
    if (argc <= 1)
        return 1;
    if (strcmp(argv[1], "-a") == 0) {
        for (int i = 0; i < sh->alias_count; i++) {
            free(sh->aliases[i].name);
            free(sh->aliases[i].value);
        }
        sh->alias_count = 0;
        return 0;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (alias_unset(sh, argv[i]) != 0) {
            dprintf(err_fd, "tsh: unalias: %s: not found\n", argv[i]);
            rc = 1;
        }
    }
    return rc;
}

static int builtin_help(int out_fd)
{
    dprintf(out_fd, "Tsukasa Shell (tsh) - POSIX Interactive Shell\n");
    dprintf(out_fd, "Built-in commands:\n");
    dprintf(out_fd, "  cd, pwd, echo, printf, export, unset, local, set, shift, read,\n");
    dprintf(out_fd, "  trap, umask, source/., eval, exec, test/[, true, false, :,\n");
    dprintf(out_fd, "  return, break, continue, exit, type, which, jobs, fg, bg, wait,\n");
    dprintf(out_fd, "  history, alias, unalias, clear, sync, help\n");
    return 0;
}

int builtin_run(tsh_state_t *sh, int argc, char **argv,
                int in_fd, int out_fd, int err_fd)
{
    if (!sh || argc <= 0 || !argv[0])
        return 0;

    const char *name = argv[0];
    if (strcmp(name, ":") == 0 || strcmp(name, "true") == 0) return 0;
    if (strcmp(name, "false") == 0) return 1;
    if (strcmp(name, "cd") == 0) return builtin_cd(sh, argc, argv, out_fd, err_fd);
    if (strcmp(name, "pwd") == 0) return builtin_pwd(sh, out_fd, err_fd);
    if (strcmp(name, "echo") == 0) return builtin_echo(argc, argv, out_fd);
    if (strcmp(name, "printf") == 0) return builtin_printf(argc, argv, out_fd, err_fd);
    if (strcmp(name, "export") == 0) return builtin_export(sh, argc, argv, out_fd, err_fd);
    if (strcmp(name, "unset") == 0) return builtin_unset(sh, argc, argv);
    if (strcmp(name, "local") == 0) return builtin_local(sh, argc, argv, err_fd);
    if (strcmp(name, "set") == 0) return builtin_set(sh, argc, argv, out_fd, err_fd);
    if (strcmp(name, "shift") == 0) return builtin_shift(sh, argc, argv, err_fd);
    if (strcmp(name, "read") == 0) return builtin_read(sh, argc, argv, in_fd, err_fd);
    if (strcmp(name, "trap") == 0) return builtin_trap(sh, argc, argv, out_fd, err_fd);
    if (strcmp(name, "umask") == 0) return builtin_umask(argc, argv, out_fd, err_fd);
    if (strcmp(name, "source") == 0 || strcmp(name, ".") == 0)
        return builtin_source(sh, argc, argv, err_fd);
    if (strcmp(name, "eval") == 0) return builtin_eval(sh, argc, argv);
    if (strcmp(name, "exec") == 0) return builtin_exec(sh, argc, argv, err_fd);
    if (strcmp(name, "test") == 0 || strcmp(name, "[") == 0)
        return builtin_test(argc, argv, err_fd);
    if (strcmp(name, "type") == 0) return builtin_type_which(sh, argc, argv, 0, out_fd, err_fd);
    if (strcmp(name, "which") == 0) return builtin_type_which(sh, argc, argv, 1, out_fd, err_fd);
    if (strcmp(name, "alias") == 0) return builtin_alias(sh, argc, argv, out_fd, err_fd);
    if (strcmp(name, "unalias") == 0) return builtin_unalias(sh, argc, argv, err_fd);
    if (strcmp(name, "clear") == 0) { write_all_fd(out_fd, "\x1b[2J\x1b[H", 7); return 0; }
    if (strcmp(name, "help") == 0) return builtin_help(out_fd);
    if (strcmp(name, "sync") == 0) { sync(); return 0; }

    if (strcmp(name, "history") == 0) {
        if (argc > 1 && strcmp(argv[1], "-c") == 0)
            history_clear();
        else
            history_print(out_fd);
        return 0;
    }

    if (strcmp(name, "jobs") == 0) {
        int long_fmt = (argc > 1 && strcmp(argv[1], "-l") == 0);
        jobs_print(sh, out_fd, long_fmt);
        return 0;
    }
    if (strcmp(name, "fg") == 0)
        return jobs_fg(sh, (argc > 1) ? argv[1] : NULL, err_fd);
    if (strcmp(name, "bg") == 0)
        return jobs_bg(sh, (argc > 1) ? argv[1] : NULL, out_fd, err_fd);
    if (strcmp(name, "wait") == 0)
        return jobs_wait_cmd(sh, argc, argv, err_fd);

    if (strcmp(name, "exit") == 0) {
        sh->exit_requested = 1;
        sh->exit_code = (argc > 1) ? atoi(argv[1]) : sh->last_status;
        return sh->exit_code;
    }
    if (strcmp(name, "return") == 0) {
        int code = (argc > 1) ? atoi(argv[1]) : sh->last_status;
        if (sh->func_depth > 0) {
            sh->return_requested = 1;
            sh->return_code = code;
        } else {
            sh->exit_requested = 1;
            sh->exit_code = code;
        }
        return code;
    }
    if (strcmp(name, "break") == 0) {
        int n = (argc > 1) ? atoi(argv[1]) : 1;
        if (n < 1) n = 1;
        if (n > sh->loop_depth) n = sh->loop_depth;
        sh->break_count = n;
        return 0;
    }
    if (strcmp(name, "continue") == 0) {
        int n = (argc > 1) ? atoi(argv[1]) : 1;
        if (n < 1) n = 1;
        if (n > sh->loop_depth) n = sh->loop_depth;
        sh->continue_count = n;
        return 0;
    }

    return 127;
}

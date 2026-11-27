/*
 * Project Tsukasa - tsh Shell Variable, Scope, Alias, and Trap Store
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

#include "vars.h"
#include "util.h"
#include "parser.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <stdio.h>
#include <ctype.h>

static int find_var_idx(tsh_state_t *sh, const char *name)
{
    if (!sh || !name)
        return -1;
    for (int i = 0; i < sh->var_count; i++) {
        if (strcmp(sh->vars[i].name, name) == 0)
            return i;
    }
    return -1;
}

static void invalidate_envp_cache(tsh_state_t *sh)
{
    if (sh->envp_cache) {
        for (int i = 0; sh->envp_cache[i]; i++)
            free(sh->envp_cache[i]);
        free(sh->envp_cache);
        sh->envp_cache = NULL;
    }
}

void vars_init(tsh_state_t *sh, char **initial_envp, const char *arg0)
{
    memset(sh, 0, sizeof(*sh));
    sh->tty_fd = -1;
    sh->shell_pid = getpid();
    sh->shell_pgid = getpgrp();
    sh->next_job_id = 1;
    sh->arg0 = tsh_strdup(arg0 ? arg0 : "tsh");

    sh->var_cap = 64;
    sh->vars = (tsh_var_t *)calloc((size_t)sh->var_cap, sizeof(tsh_var_t));

    if (initial_envp) {
        for (int i = 0; initial_envp[i]; i++) {
            const char *eq = strchr(initial_envp[i], '=');
            if (eq && eq != initial_envp[i]) {
                char *name = tsh_strndup(initial_envp[i], (size_t)(eq - initial_envp[i]));
                if (name) {
                    var_set(sh, name, eq + 1, 1);
                    free(name);
                }
            }
        }
    }

    if (!var_is_set(sh, "PATH"))
        var_set(sh, "PATH", "/bin:/usr/bin:/sbin:.", 1);
    if (!var_is_set(sh, "HOME"))
        var_set(sh, "HOME", "/", 1);
    if (!var_is_set(sh, "SHELL"))
        var_set(sh, "SHELL", "/bin/tsh", 1);
    if (!var_is_set(sh, "IFS"))
        var_set(sh, "IFS", " \t\n", 0);

    char cwd[1024];
    if (getcwd(cwd, sizeof(cwd)))
        var_set(sh, "PWD", cwd, 1);

    g_tsh = sh;
}

void vars_cleanup(tsh_state_t *sh)
{
    if (!sh)
        return;

    while (sh->scope_depth > 0)
        var_pop_scope(sh);

    invalidate_envp_cache(sh);

    for (int i = 0; i < sh->var_count; i++) {
        free(sh->vars[i].name);
        free(sh->vars[i].value);
    }
    free(sh->vars);
    sh->vars = NULL;
    sh->var_count = 0;
    sh->var_cap = 0;

    if (sh->arg0) {
        free(sh->arg0);
        sh->arg0 = NULL;
    }
    for (int i = 0; i < sh->pos_count; i++)
        free(sh->pos_params[i]);
    free(sh->pos_params);
    sh->pos_params = NULL;
    sh->pos_count = 0;

    for (int i = 0; i < sh->func_count; i++) {
        free(sh->funcs[i].name);
        parser_node_unref(sh->funcs[i].body);
    }
    sh->func_count = 0;

    for (int i = 0; i < sh->alias_count; i++) {
        free(sh->aliases[i].name);
        free(sh->aliases[i].value);
    }
    sh->alias_count = 0;

    for (int i = 0; i < TSH_MAX_TRAPS; i++) {
        free(sh->traps[i]);
        sh->traps[i] = NULL;
    }
    free(sh->exit_trap);
    sh->exit_trap = NULL;

    for (int i = 0; i < TSH_MAX_JOBS; i++) {
        if (sh->jobs[i].cmd_str) {
            free(sh->jobs[i].cmd_str);
            sh->jobs[i].cmd_str = NULL;
        }
        sh->jobs[i].used = 0;
    }

    if (g_tsh == sh)
        g_tsh = NULL;
}

const char *var_get(tsh_state_t *sh, const char *name)
{
    int idx = find_var_idx(sh, name);
    if (idx < 0)
        return NULL;
    return sh->vars[idx].value;
}

int var_is_set(tsh_state_t *sh, const char *name)
{
    return find_var_idx(sh, name) >= 0;
}

int var_set(tsh_state_t *sh, const char *name, const char *value, int export_flag)
{
    if (!sh || !name || !name[0])
        return -1;
    if (!value)
        value = "";

    int idx = find_var_idx(sh, name);
    if (idx >= 0) {
        char *nv = tsh_strdup(value);
        if (!nv)
            return -1;
        free(sh->vars[idx].value);
        sh->vars[idx].value = nv;
        if (export_flag)
            sh->vars[idx].exported = 1;
        invalidate_envp_cache(sh);
        return 0;
    }

    if (sh->var_count >= sh->var_cap) {
        int ncap = sh->var_cap ? sh->var_cap * 2 : 64;
        tsh_var_t *nv = (tsh_var_t *)realloc(sh->vars, (size_t)ncap * sizeof(tsh_var_t));
        if (!nv)
            return -1;
        sh->vars = nv;
        sh->var_cap = ncap;
    }

    char *kn = tsh_strdup(name);
    char *kv = tsh_strdup(value);
    if (!kn || !kv) {
        free(kn);
        free(kv);
        return -1;
    }

    sh->vars[sh->var_count].name = kn;
    sh->vars[sh->var_count].value = kv;
    sh->vars[sh->var_count].exported = export_flag ? 1 : 0;
    sh->vars[sh->var_count].readonly = 0;
    sh->var_count++;
    invalidate_envp_cache(sh);
    return 0;
}

int var_export(tsh_state_t *sh, const char *name)
{
    int idx = find_var_idx(sh, name);
    if (idx < 0)
        return var_set(sh, name, "", 1);
    sh->vars[idx].exported = 1;
    invalidate_envp_cache(sh);
    return 0;
}

int var_unset(tsh_state_t *sh, const char *name)
{
    int idx = find_var_idx(sh, name);
    if (idx < 0)
        return 0;
    free(sh->vars[idx].name);
    free(sh->vars[idx].value);
    if (idx < sh->var_count - 1)
        sh->vars[idx] = sh->vars[sh->var_count - 1];
    sh->var_count--;
    invalidate_envp_cache(sh);
    return 0;
}

int var_push_scope(tsh_state_t *sh, char **new_pos, int new_pos_count)
{
    if (!sh || sh->scope_depth >= TSH_MAX_SCOPES)
        return -1;

    tsh_scope_t *sc = &sh->scopes[sh->scope_depth++];
    sc->saved = NULL;
    sc->count = 0;
    sc->cap = 0;
    sc->pos_params = sh->pos_params;
    sc->pos_count = sh->pos_count;

    sh->pos_params = NULL;
    sh->pos_count = 0;
    if (new_pos_count > 0 && new_pos)
        var_set_positional(sh, new_pos, new_pos_count);
    return 0;
}

void var_pop_scope(tsh_state_t *sh)
{
    if (!sh || sh->scope_depth <= 0)
        return;

    tsh_scope_t *sc = &sh->scopes[--sh->scope_depth];
    for (int i = sc->count - 1; i >= 0; i--) {
        tsh_local_saved_t *sv = &sc->saved[i];
        if (sv->existed) {
            var_set(sh, sv->name, sv->old_value ? sv->old_value : "", sv->old_exported);
            int idx = find_var_idx(sh, sv->name);
            if (idx >= 0)
                sh->vars[idx].exported = sv->old_exported;
        } else {
            var_unset(sh, sv->name);
        }
        free(sv->name);
        free(sv->old_value);
    }
    free(sc->saved);
    sc->saved = NULL;
    sc->count = 0;
    sc->cap = 0;

    for (int i = 0; i < sh->pos_count; i++)
        free(sh->pos_params[i]);
    free(sh->pos_params);
    sh->pos_params = sc->pos_params;
    sh->pos_count = sc->pos_count;
    invalidate_envp_cache(sh);
}

int var_make_local(tsh_state_t *sh, const char *name, const char *value, int has_value)
{
    if (!sh || !tsh_is_valid_name(name))
        return -1;

    if (sh->scope_depth > 0) {
        tsh_scope_t *sc = &sh->scopes[sh->scope_depth - 1];
        int already_saved = 0;
        for (int i = 0; i < sc->count; i++) {
            if (strcmp(sc->saved[i].name, name) == 0) {
                already_saved = 1;
                break;
            }
        }
        if (!already_saved) {
            if (sc->count >= sc->cap) {
                int ncap = sc->cap ? sc->cap * 2 : 8;
                tsh_local_saved_t *ns = (tsh_local_saved_t *)realloc(
                    sc->saved, (size_t)ncap * sizeof(tsh_local_saved_t));
                if (!ns)
                    return -1;
                sc->saved = ns;
                sc->cap = ncap;
            }
            tsh_local_saved_t *sv = &sc->saved[sc->count++];
            sv->name = tsh_strdup(name);
            int idx = find_var_idx(sh, name);
            if (idx >= 0) {
                sv->existed = 1;
                sv->old_value = tsh_strdup(sh->vars[idx].value);
                sv->old_exported = sh->vars[idx].exported;
            } else {
                sv->existed = 0;
                sv->old_value = NULL;
                sv->old_exported = 0;
            }
        }
    }

    if (has_value)
        return var_set(sh, name, value, 0);
    if (!var_is_set(sh, name))
        return var_set(sh, name, "", 0);
    return 0;
}

void var_set_positional(tsh_state_t *sh, char **params, int count)
{
    for (int i = 0; i < sh->pos_count; i++)
        free(sh->pos_params[i]);
    free(sh->pos_params);
    sh->pos_params = NULL;
    sh->pos_count = 0;

    if (count <= 0 || !params)
        return;

    sh->pos_params = (char **)calloc((size_t)count, sizeof(char *));
    if (!sh->pos_params)
        return;
    for (int i = 0; i < count; i++)
        sh->pos_params[i] = tsh_strdup(params[i] ? params[i] : "");
    sh->pos_count = count;
}

int var_shift_positional(tsh_state_t *sh, int n)
{
    if (n < 0 || n > sh->pos_count)
        return -1;
    if (n == 0)
        return 0;
    for (int i = 0; i < n; i++)
        free(sh->pos_params[i]);
    int rem = sh->pos_count - n;
    for (int i = 0; i < rem; i++)
        sh->pos_params[i] = sh->pos_params[i + n];
    sh->pos_count = rem;
    return 0;
}

char **vars_build_envp(tsh_state_t *sh)
{
    invalidate_envp_cache(sh);

    int exp_count = 0;
    for (int i = 0; i < sh->var_count; i++) {
        if (sh->vars[i].exported)
            exp_count++;
    }

    char **envp = (char **)calloc((size_t)(exp_count + 1), sizeof(char *));
    if (!envp)
        return NULL;

    int k = 0;
    for (int i = 0; i < sh->var_count; i++) {
        if (!sh->vars[i].exported)
            continue;
        size_t nlen = strlen(sh->vars[i].name);
        size_t vlen = strlen(sh->vars[i].value);
        char *entry = (char *)malloc(nlen + 1 + vlen + 1);
        if (!entry)
            continue;
        memcpy(entry, sh->vars[i].name, nlen);
        entry[nlen] = '=';
        memcpy(entry + nlen + 1, sh->vars[i].value, vlen + 1);
        envp[k++] = entry;
    }
    envp[k] = NULL;
    sh->envp_cache = envp;
    return envp;
}

void func_set(tsh_state_t *sh, const char *name, tsh_node_t *body)
{
    if (!sh || !name || !body)
        return;
    for (int i = 0; i < sh->func_count; i++) {
        if (strcmp(sh->funcs[i].name, name) == 0) {
            parser_node_unref(sh->funcs[i].body);
            sh->funcs[i].body = parser_node_ref(body);
            return;
        }
    }
    if (sh->func_count >= TSH_MAX_FUNCS)
        return;
    sh->funcs[sh->func_count].name = tsh_strdup(name);
    sh->funcs[sh->func_count].body = parser_node_ref(body);
    sh->func_count++;
}

tsh_node_t *func_get(tsh_state_t *sh, const char *name)
{
    if (!sh || !name)
        return NULL;
    for (int i = 0; i < sh->func_count; i++) {
        if (strcmp(sh->funcs[i].name, name) == 0)
            return sh->funcs[i].body;
    }
    return NULL;
}

int func_unset(tsh_state_t *sh, const char *name)
{
    if (!sh || !name)
        return -1;
    for (int i = 0; i < sh->func_count; i++) {
        if (strcmp(sh->funcs[i].name, name) == 0) {
            free(sh->funcs[i].name);
            parser_node_unref(sh->funcs[i].body);
            if (i < sh->func_count - 1)
                sh->funcs[i] = sh->funcs[sh->func_count - 1];
            sh->func_count--;
            return 0;
        }
    }
    return 0;
}

void alias_set(tsh_state_t *sh, const char *name, const char *value)
{
    if (!sh || !name || !value)
        return;
    for (int i = 0; i < sh->alias_count; i++) {
        if (strcmp(sh->aliases[i].name, name) == 0) {
            free(sh->aliases[i].value);
            sh->aliases[i].value = tsh_strdup(value);
            return;
        }
    }
    if (sh->alias_count >= TSH_MAX_ALIASES)
        return;
    sh->aliases[sh->alias_count].name = tsh_strdup(name);
    sh->aliases[sh->alias_count].value = tsh_strdup(value);
    sh->alias_count++;
}

const char *alias_get(tsh_state_t *sh, const char *name)
{
    if (!sh || !name)
        return NULL;
    for (int i = 0; i < sh->alias_count; i++) {
        if (strcmp(sh->aliases[i].name, name) == 0)
            return sh->aliases[i].value;
    }
    return NULL;
}

int alias_unset(tsh_state_t *sh, const char *name)
{
    if (!sh || !name)
        return -1;
    for (int i = 0; i < sh->alias_count; i++) {
        if (strcmp(sh->aliases[i].name, name) == 0) {
            free(sh->aliases[i].name);
            free(sh->aliases[i].value);
            if (i < sh->alias_count - 1)
                sh->aliases[i] = sh->aliases[sh->alias_count - 1];
            sh->alias_count--;
            return 0;
        }
    }
    return -1;
}

int trap_parse_signal(const char *spec)
{
    if (!spec || !spec[0])
        return -1;
    if (strcasecmp(spec, "EXIT") == 0 || strcmp(spec, "0") == 0)
        return 0;
    const char *s = spec;
    if (strncasecmp(s, "SIG", 3) == 0)
        s += 3;
    if (strcasecmp(s, "HUP") == 0) return SIGHUP;
    if (strcasecmp(s, "INT") == 0) return SIGINT;
    if (strcasecmp(s, "QUIT") == 0) return SIGQUIT;
    if (strcasecmp(s, "TERM") == 0) return SIGTERM;
    if (strcasecmp(s, "USR1") == 0) return SIGUSR1;
    if (strcasecmp(s, "USR2") == 0) return SIGUSR2;
    if (strcasecmp(s, "TSTP") == 0) return SIGTSTP;
    if (strcasecmp(s, "CONT") == 0) return SIGCONT;
    if (strcasecmp(s, "CHLD") == 0) return SIGCHLD;
    if (isdigit((unsigned char)spec[0])) {
        int n = atoi(spec);
        if (n >= 0 && n < TSH_MAX_TRAPS)
            return n;
    }
    return -1;
}

const char *trap_signal_name(int sig)
{
    switch (sig) {
    case 0: return "EXIT";
    case SIGHUP: return "SIGHUP";
    case SIGINT: return "SIGINT";
    case SIGQUIT: return "SIGQUIT";
    case SIGTERM: return "SIGTERM";
    case SIGUSR1: return "SIGUSR1";
    case SIGUSR2: return "SIGUSR2";
    case SIGTSTP: return "SIGTSTP";
    case SIGCONT: return "SIGCONT";
    case SIGCHLD: return "SIGCHLD";
    default: return "SIGNAL";
    }
}

int trap_set(tsh_state_t *sh, int sig, const char *action)
{
    if (!sh || sig < 0 || sig >= TSH_MAX_TRAPS)
        return -1;
    if (sig == 0) {
        free(sh->exit_trap);
        sh->exit_trap = (action && action[0]) ? tsh_strdup(action) : NULL;
        return 0;
    }
    free(sh->traps[sig]);
    sh->traps[sig] = (action && action[0]) ? tsh_strdup(action) : NULL;
    return 0;
}

static tsh_state_t g_compat_state;
static int g_compat_active = 0;

void env_init(char **initial_envp)
{
    if (!g_tsh) {
        vars_init(&g_compat_state, initial_envp, "tsh");
        g_compat_active = 1;
    }
}

const char *env_get(const char *name)
{
    if (!g_tsh)
        return NULL;
    return var_get(g_tsh, name);
}

int env_set(const char *name, const char *value)
{
    if (!g_tsh)
        return -1;
    return var_set(g_tsh, name, value, 1);
}

char **env_get_all(void)
{
    if (!g_tsh)
        return NULL;
    return vars_build_envp(g_tsh);
}

void env_cleanup(void)
{
    if (g_compat_active && g_tsh == &g_compat_state) {
        vars_cleanup(&g_compat_state);
        g_compat_active = 0;
    }
}

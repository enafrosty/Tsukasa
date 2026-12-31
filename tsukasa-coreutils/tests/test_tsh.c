/*
 * Project Tsukasa - Automated POSIX Interactive Shell (tsh) Guest Test Suite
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <signal.h>
#include <termios.h>
#include <time.h>
#include "../../scripts/test/tsk_test.h"

static int run_tsh_capture(const char *script, char *out, size_t out_cap,
                           char *err_buf, size_t err_cap, int *exit_code)
{
    int p_out[2], p_err[2];
    if (pipe(p_out) != 0 || pipe(p_err) != 0)
        return -1;

    pid_t pid = fork();
    if (pid < 0) {
        close(p_out[0]); close(p_out[1]);
        close(p_err[0]); close(p_err[1]);
        return -1;
    }

    if (pid == 0) {
        close(p_out[0]);
        close(p_err[0]);
        dup2(p_out[1], STDOUT_FILENO);
        dup2(p_err[1], STDERR_FILENO);
        close(p_out[1]);
        close(p_err[1]);

        char *const argv[] = { "/bin/tsh", "-c", (char *)script, NULL };
        char *const envp[] = {
            "PATH=/bin:/usr/bin:/sbin",
            "HOME=/tmp/tsh_test_home",
            "TERM=xterm",
            NULL
        };
        execve("/bin/tsh", argv, envp);
        _exit(127);
    }

    close(p_out[1]);
    close(p_err[1]);

    int ofl = fcntl(p_out[0], F_GETFL);
    int efl = fcntl(p_err[0], F_GETFL);
    if (ofl >= 0) fcntl(p_out[0], F_SETFL, ofl | O_NONBLOCK);
    if (efl >= 0) fcntl(p_err[0], F_SETFL, efl | O_NONBLOCK);

    size_t olen = 0, elen = 0;
    int out_open = 1, err_open = 1;
    int st = 0;
    int reaped = 0;

    while (out_open || err_open) {
        struct pollfd pfds[2];
        nfds_t nfds = 0;
        if (out_open) {
            pfds[nfds].fd = p_out[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (err_open) {
            pfds[nfds].fd = p_err[0];
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        if (nfds > 0)
            (void)poll(pfds, nfds, reaped ? 0 : 20);

        if (out_open) {
            for (;;) {
                char tmp[256];
                ssize_t n = read(p_out[0], tmp, sizeof(tmp));
                if (n > 0) {
                    size_t copy = (olen + (size_t)n < out_cap) ? (size_t)n : (out_cap - 1 - olen);
                    if (copy > 0) {
                        memcpy(out + olen, tmp, copy);
                        olen += copy;
                    }
                    continue;
                }
                if (n == 0)
                    out_open = 0;
                else if (errno != EINTR && errno != EAGAIN)
                    out_open = 0;
                break;
            }
        }
        if (err_open) {
            for (;;) {
                char tmp[256];
                ssize_t n = read(p_err[0], tmp, sizeof(tmp));
                if (n > 0) {
                    if (err_buf && err_cap > 0) {
                        size_t copy = (elen + (size_t)n < err_cap) ? (size_t)n : (err_cap - 1 - elen);
                        if (copy > 0) {
                            memcpy(err_buf + elen, tmp, copy);
                            elen += copy;
                        }
                    }
                    continue;
                }
                if (n == 0)
                    err_open = 0;
                else if (errno != EINTR && errno != EAGAIN)
                    err_open = 0;
                break;
            }
        }

        if (!reaped) {
            pid_t w = waitpid(pid, &st, WNOHANG);
            if (w == pid)
                reaped = 1;
        } else {
            break;
        }
    }
    close(p_out[0]);
    close(p_err[0]);

    if (out_cap > 0)
        out[olen] = '\0';
    if (err_buf && err_cap > 0)
        err_buf[elen] = '\0';

    while (!reaped) {
        pid_t w = waitpid(pid, &st, 0);
        if (w == pid || (w < 0 && errno != EINTR))
            reaped = 1;
    }
    if (exit_code)
        *exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    return 0;
}

static int pty_wait_for(int mfd, char *acc, size_t acc_cap, size_t *acc_len,
                        const char *needle, int timeout_ms)
{
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0)
        return 0;
    while (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
        if (strstr(acc, needle))
            return 1;
        long elapsed = (now.tv_sec - start.tv_sec) * 1000 +
                       (now.tv_nsec - start.tv_nsec) / 1000000;
        if (elapsed >= timeout_ms || *acc_len == acc_cap - 1)
            break;
        struct pollfd pfd = { .fd = mfd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 25);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            char tmp[256];
            ssize_t n = read(mfd, tmp, sizeof(tmp));
            if (n > 0) {
                size_t copy = (*acc_len + (size_t)n < acc_cap) ? (size_t)n : (acc_cap - 1 - *acc_len);
                if (copy > 0) {
                    memcpy(acc + *acc_len, tmp, copy);
                    *acc_len += copy;
                    acc[*acc_len] = '\0';
                }
                if (strstr(acc, needle))
                    return 1;
                continue;
            }
        }
    }
    return strstr(acc, needle) != NULL;
}

static int test_path_components(void)
{
    static const struct {
        const char *command;
        const char *output;
    } cases[] = {
        { "/bin/basename /one//two.txt/// .txt", "two\n" },
        { "/bin/basename name name", "name\n" },
        { "/bin/basename ////", "/\n" },
        { "/bin/basename -- -file", "-file\n" },
        { "/bin/dirname /one//two///", "/one\n" },
        { "/bin/dirname /one", "/\n" },
        { "/bin/dirname ////", "/\n" },
        { "/bin/dirname 'two words'", ".\n" },
        { "/bin/basename", NULL },
        { "/bin/dirname", NULL },
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char out[128], err[128];
        int rc = -1;
        if (run_tsh_capture(cases[i].command, out, sizeof(out), err, sizeof(err), &rc) ||
            (cases[i].output ? rc != 0 || err[0] || strcmp(out, cases[i].output) != 0
                             : rc <= 0 || out[0] || !err[0])) {
            TSK_TEST_FAIL("tsh", "path_components", cases[i].command);
            return 1;
        }
    }
    TSK_TEST_PASS("tsh", "path_components");
    return 0;
}

static int test_expansions(void)
{
    char out[1024], err[512];
    int rc = -1;

    if (run_tsh_capture("VAR=42; echo $((VAR + 8)) $(echo ok)", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "50 ok\n") != 0) {
        TSK_TEST_FAIL("tsh", "expansions", "VAR=42 arith + cmdsub mismatch");
        return 1;
    }

    if (run_tsh_capture("A=hello; EMPTY=''; echo ${A}:${#A}:${UNSET:-def}:${EMPTY:-fb}:${EMPTY-nf}:${UNSET:=setv}:$UNSET:${A:+yes}",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "hello:5:def:fb::setv:setv:yes\n") != 0) {
        TSK_TEST_FAIL("tsh", "expansions", "braced parameter expansions mismatch");
        return 1;
    }

    if (run_tsh_capture("set -- x y z; echo $#:$1:$2:$3:$*; false; echo $?; test $$ -gt 0 && echo pid_ok",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "3:x:y:z:x y z\n1\npid_ok\n") != 0) {
        TSK_TEST_FAIL("tsh", "expansions", "special params $?/$$/$#/$* mismatch");
        return 1;
    }

    if (run_tsh_capture("echo ${MISSING:?missing_msg}", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc == 0 || !strstr(err, "missing_msg")) {
        TSK_TEST_FAIL("tsh", "expansions", "${:?msg} did not fail with message");
        return 1;
    }

    TSK_TEST_PASS("tsh", "expansions");
    return 0;
}

static int test_quoting_arith_cmdsub(void)
{
    char out[1024], err[512];
    int rc = -1;

    if (run_tsh_capture("X=9; echo '$X $((1+1))' \"$X $((2+3*4))\" $(echo $(echo nested)) `echo bt`",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "$X $((1+1)) 9 14 nested bt\n") != 0) {
        TSK_TEST_FAIL("tsh", "quoting_arith_cmdsub", "quoting/nested cmdsub/backticks mismatch");
        return 1;
    }

    if (run_tsh_capture("a=5; echo $((a += 3, a > 7 ? (a << 1) : 0)) $a",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "16 8\n") != 0) {
        TSK_TEST_FAIL("tsh", "quoting_arith_cmdsub", "complex arithmetic operators mismatch");
        return 1;
    }

    if (run_tsh_capture("echo ~ ~/sub", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "/tmp/tsh_test_home /tmp/tsh_test_home/sub\n") != 0) {
        TSK_TEST_FAIL("tsh", "quoting_arith_cmdsub", "tilde expansion mismatch");
        return 1;
    }

    TSK_TEST_PASS("tsh", "quoting_arith_cmdsub");
    return 0;
}

static int test_symbolic_links(void)
{
    char out[256], err[256];
    int rc = -1;
    if (mkdir("/tmp/tsh_links", 0755) != 0) {
        TSK_TEST_FAIL("coreutils", "symbolic_links", "could not create scratch directory");
        return 1;
    }
    int failed = run_tsh_capture(
        "cd /tmp/tsh_links && /bin/ln -s 'missing file' dangling && "
        "/bin/readlink dangling && /bin/readlink -n dangling && echo end && "
        "/bin/ln -s -- ../target . && /bin/readlink -- target",
        out, sizeof(out), err, sizeof(err), &rc) != 0 || rc != 0 || err[0] ||
        strcmp(out, "missing file\nmissing fileend\n../target\n") != 0;
    if (!failed) {
        failed = run_tsh_capture("/bin/ln -s replacement /tmp/tsh_links/dangling",
                                 out, sizeof(out), err, sizeof(err), &rc) != 0 ||
                 rc == 0 || !err[0] ||
                 run_tsh_capture("/bin/readlink /tmp/tsh_links/dangling",
                                 out, sizeof(out), err, sizeof(err), &rc) != 0 ||
                 rc != 0 || strcmp(out, "missing file\n") != 0;
    }
    unlink("/tmp/tsh_links/dangling");
    unlink("/tmp/tsh_links/target");
    rmdir("/tmp/tsh_links");
    if (failed) {
        TSK_TEST_FAIL("coreutils", "symbolic_links", "target, output or overwrite mismatch");
        return 1;
    }
    TSK_TEST_PASS("coreutils", "symbolic_links");
    return 0;
}

static int test_large_listing(void)
{
    enum { FILES = 270 };
    const char *dir = "/tmp/tsh_many";
    char path[64], out[FILES * 6 + 16], err[256];
    int rc = -1;
    if (mkdir(dir, 0700) != 0) {
        TSK_TEST_FAIL("coreutils", "large_listing", "mkdir failed");
        return 1;
    }

    int first = FILES;
    int failed = 0;
    while (first > 0) {
        snprintf(path, sizeof(path), "%s/f%03d", dir, first - 1);
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0)
            break;
        first--;
        if (close(fd) != 0) {
            failed = 1;
            break;
        }
    }

    if (first != 0 || failed ||
        run_tsh_capture("/bin/ls /tmp/tsh_many", out, sizeof(out),
                        err, sizeof(err), &rc) != 0 || rc != 0 || err[0])
        failed = 1;
    for (int i = first; i < FILES; i++) {
        if (!failed) {
            snprintf(path, sizeof(path), "f%03d  ", i);
            failed = strncmp(out + i * 6, path, 6) != 0;
        }
        snprintf(path, sizeof(path), "%s/f%03d", dir, i);
        if (unlink(path) != 0)
            failed = 1;
    }
    if (rmdir(dir) != 0 || failed || strcmp(out + FILES * 6, "\n") != 0) {
        TSK_TEST_FAIL("coreutils", "large_listing", "setup, sorted output or cleanup failed");
        return 1;
    }
    TSK_TEST_PASS("coreutils", "large_listing");
    return 0;
}

static int test_long_listing(void)
{
    const char *path = "/tmp/tsh_listing";
    const char *link = "/tmp/tsh_dangling";
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        TSK_TEST_FAIL("coreutils", "long_listing", "could not create file");
        return 1;
    }
    struct stat st;
    struct tm tm;
    char date[32], out[512], err[256];
    int rc = -1;
    int failed = close(fd) != 0 || chown(path, 123, 456) != 0 ||
                 chmod(path, 04751) != 0 || stat(path, &st) != 0 ||
                 !localtime_r(&st.st_mtime, &tm) ||
                 !strftime(date, sizeof(date), "%Y-%m-%d %H:%M", &tm) ||
                 run_tsh_capture("/bin/ls -n /tmp/tsh_listing", out, sizeof(out),
                                 err, sizeof(err), &rc) != 0 ||
                 rc != 0 || err[0] || strncmp(out, "-rwsr-x--x ", 11) != 0 ||
                 !strstr(out, " 123 456 ") || !strstr(out, date) ||
                 !strstr(out, " /tmp/tsh_listing\n");
    unlink(path);
    if (!failed && symlink("missing", link) == 0) {
        failed = run_tsh_capture("/bin/ls -l /tmp/tsh_dangling", out, sizeof(out),
                                 err, sizeof(err), &rc) != 0 ||
                 rc != 0 || err[0] || out[0] != 'l' ||
                 !strstr(out, " /tmp/tsh_dangling -> missing\n");
        unlink(link);
    } else {
        failed = 1;
    }
    if (failed) {
        TSK_TEST_FAIL("coreutils", "long_listing", "mode, identity, date or link mismatch");
        return 1;
    }
    TSK_TEST_PASS("coreutils", "long_listing");
    return 0;
}

static int test_globbing(void)
{
    mkdir("/tmp/tsh_glob", 0755);
    int fd;
    fd = open("/tmp/tsh_glob/a1.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) close(fd);
    fd = open("/tmp/tsh_glob/a2.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) close(fd);
    fd = open("/tmp/tsh_glob/b1.log", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) close(fd);
    fd = open("/tmp/tsh_glob/.hidden", O_WRONLY | O_CREAT | O_TRUNC, 0644); if (fd >= 0) close(fd);

    char out[1024], err[512];
    int rc = -1;
    if (run_tsh_capture("echo /tmp/tsh_glob/a*.txt '|' /tmp/tsh_glob/?1.* '|' \"/tmp/tsh_glob/a*.txt\"",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 ||
        strcmp(out, "/tmp/tsh_glob/a1.txt /tmp/tsh_glob/a2.txt | /tmp/tsh_glob/a1.txt /tmp/tsh_glob/b1.log | /tmp/tsh_glob/a*.txt\n") != 0) {
        unlink("/tmp/tsh_glob/a1.txt");
        unlink("/tmp/tsh_glob/a2.txt");
        unlink("/tmp/tsh_glob/b1.log");
        unlink("/tmp/tsh_glob/.hidden");
        rmdir("/tmp/tsh_glob");
        TSK_TEST_FAIL("tsh", "globbing", "pathname globbing or quote skip mismatch");
        return 1;
    }

    unlink("/tmp/tsh_glob/a1.txt");
    unlink("/tmp/tsh_glob/a2.txt");
    unlink("/tmp/tsh_glob/b1.log");
    unlink("/tmp/tsh_glob/.hidden");
    rmdir("/tmp/tsh_glob");
    TSK_TEST_PASS("tsh", "globbing");
    return 0;
}

static int test_pipelines_redirs_heredocs(void)
{
    char out[1024], err[512];
    int rc = -1;

    if (run_tsh_capture("true | false", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 1 ||
        run_tsh_capture("false | true", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0) {
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "wrong last command status");
        return 1;
    }

    char oversized[32 * 7 + 6] = "";
    for (int i = 0; i < 32; i++)
        strcat(oversized, "true | ");
    strcat(oversized, "false");
    if (run_tsh_capture(oversized, out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 1 || !strstr(err, "pipeline exceeds 32 commands")) {
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "oversized pipeline accepted");
        return 1;
    }

    if (run_tsh_capture("printf \"cherry\\napple\\nbanana\\napple\\n\" | /bin/sort | /bin/uniq | /bin/grep -v banana | /bin/wc -l",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || !strstr(out, "2")) {
        dprintf(1, "[DBG] pipe rc=%d out='%s' err='%s'\n", rc, out, err);
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "multi-stage pipeline failed");
        return 1;
    }

    if (run_tsh_capture("f() { echo out_msg; echo err_msg >&2; }; f > /tmp/tsh_r.txt 2>&1; /bin/cat /tmp/tsh_r.txt; rm -f /tmp/tsh_r.txt",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "out_msg\nerr_msg\n") != 0) {
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "2>&1 redirection capture failed");
        return 1;
    }

    if (run_tsh_capture("f() { echo out_msg; echo err_msg >&2; }; f 2>&1 > /tmp/tsh_r.txt; echo split; /bin/cat /tmp/tsh_r.txt; rm -f /tmp/tsh_r.txt",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "err_msg\nsplit\nout_msg\n") != 0 || err[0]) {
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "reversed redirection order failed");
        return 1;
    }

    if (run_tsh_capture("f() { echo both_out; echo both_err >&2; }; f &> /tmp/tsh_both.txt; /bin/cat /tmp/tsh_both.txt; rm -f /tmp/tsh_both.txt",
                        out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "both_out\nboth_err\n") != 0) {
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "&> redirection capture failed");
        return 1;
    }

    const char *hd_script =
        "NAME=tsukasa\n"
        "/bin/cat <<EOF\n"
        "hi $NAME\n"
        "EOF\n"
        "/bin/cat <<'EOF'\n"
        "lit $NAME\n"
        "EOF\n"
        "/bin/cat <<-EOF\n"
        "\t\tindented\n"
        "\tEOF\n";

    if (run_tsh_capture(hd_script, out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, "hi tsukasa\nlit $NAME\nindented\n") != 0) {
        TSK_TEST_FAIL("tsh", "pipelines_redirs_heredocs", "heredoc << / <<'EOF' / <<- failed");
        return 1;
    }

    TSK_TEST_PASS("tsh", "pipelines_redirs_heredocs");
    return 0;
}

static int test_control_flow_and_funcs(void)
{
    char out[1024], err[512];
    int rc = -1;

    const char *cf_script =
        "false || echo recovered\n"
        "true && echo yes\n"
        "! false && echo neg_ok\n"
        "if false; then echo no; elif true; then echo elif_ok; else echo no2; fi\n"
        "sum=0; for i in 1 2 3 4 5; do if [ $i -eq 2 ]; then continue; fi; if [ $i -eq 5 ]; then break; fi; sum=$((sum + i)); done; echo for=$sum\n"
        "w=0; while [ $w -lt 3 ]; do w=$((w + 1)); done; echo while=$w\n"
        "u=3; until [ $u -eq 0 ]; do u=$((u - 1)); done; echo until=$u\n"
        "case hello in foo|bar) echo bad;; hel*) echo case_ok;; *) echo def;; esac\n"
        "cd /; (cd /tmp && pwd); pwd\n"
        "x=outer\n"
        "myfn() { local x=inner; echo fn:$x:$1; return 7; }\n"
        "myfn arg1\n"
        "echo after:$?:$x\n";

    const char *expected =
        "recovered\n"
        "yes\n"
        "neg_ok\n"
        "elif_ok\n"
        "for=8\n"
        "while=3\n"
        "until=0\n"
        "case_ok\n"
        "/tmp\n"
        "/\n"
        "fn:inner:arg1\n"
        "after:7:outer\n";

    if (run_tsh_capture(cf_script, out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        strcmp(out, expected) != 0) {
        TSK_TEST_FAIL("tsh", "control_flow_and_funcs", "control flow / subshell / function mismatch");
        return 1;
    }

    TSK_TEST_PASS("tsh", "control_flow_and_funcs");
    return 0;
}

static int test_builtins_traps_and_bg(void)
{
    char out[1024], err[512];
    int rc = -1;

    int sfd = open("/tmp/tsh_src.sh", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (sfd >= 0) {
        const char *src = "SOURCED_VAL=\"from_src_$1\"\n";
        write(sfd, src, strlen(src));
        close(sfd);
    }

    const char *b_script =
        "printf '%s-%03d\\n' hi 7\n"
        "umask 027; umask\n"
        ". /tmp/tsh_src.sh arg9; echo $SOURCED_VAL\n"
        "eval 'EV=ok'; echo $EV\n"
        "set -- p1 p2 p3; shift 2; echo $#:$1\n"
        "echo 'one two three' | { read a b; echo \"$a|$b\"; }\n"
        "alias say='echo aliased'; say hi; unalias say\n"
        "type cd | /bin/grep builtin > /dev/null && echo type_ok\n"
        "(echo bg_ok > /tmp/tsh_bg.out) &\n"
        "bgpid=$!; wait $bgpid; /bin/cat /tmp/tsh_bg.out\n"
        "trap 'echo TRAP_EXIT' EXIT\n";

    const char *expected =
        "hi-007\n"
        "0027\n"
        "from_src_arg9\n"
        "ok\n"
        "1:p3\n"
        "one|two three\n"
        "aliased hi\n"
        "type_ok\n"
        "bg_ok\n"
        "TRAP_EXIT\n";

    if (run_tsh_capture(b_script, out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, expected) != 0) {
        dprintf(1, "[DBG] builtins rc=%d out='%s' err='%s'\n", rc, out, err);
        unlink("/tmp/tsh_src.sh");
        unlink("/tmp/tsh_bg.out");
        TSK_TEST_FAIL("tsh", "builtins_traps_bg", "builtins/trap/source/bg mismatch");
        return 1;
    }

    if (run_tsh_capture("set -u; echo $UNDEF_VAR_X", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc == 0) {
        unlink("/tmp/tsh_src.sh");
        unlink("/tmp/tsh_bg.out");
        TSK_TEST_FAIL("tsh", "builtins_traps_bg", "set -u did not fail on unset var");
        return 1;
    }

    unlink("/tmp/tsh_src.sh");
    unlink("/tmp/tsh_bg.out");
    TSK_TEST_PASS("tsh", "builtins_traps_bg");
    return 0;
}

static int test_interactive_pty_job_control_and_tab(void)
{
    mkdir("/tmp/tsh_test_home", 0755);
    int rcfd = open("/tmp/tsh_test_home/.tshrc", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (rcfd >= 0) {
        const char *rc_content = "RC_LOADED=yes\n";
        write(rcfd, rc_content, strlen(rc_content));
        close(rcfd);
    }
    unlink("/tmp/tsh_test_home/.tsh_history");

    int mfd = open("/dev/ptmx", O_RDWR);
    unsigned int ptn = 0;
    int unlock = 0;
    if (mfd < 0 || ioctl(mfd, TIOCGPTN, &ptn) != 0 || ioctl(mfd, TIOCSPTLCK, &unlock) != 0) {
        if (mfd >= 0) close(mfd);
        TSK_TEST_FAIL("tsh", "pty_job_control_tab", "open /dev/ptmx failed");
        return 1;
    }

    char pts_path[32];
    snprintf(pts_path, sizeof(pts_path), "/dev/pts/%u", ptn);

    pid_t pid = fork();
    if (pid < 0) {
        close(mfd);
        TSK_TEST_FAIL("tsh", "pty_job_control_tab", "fork failed");
        return 1;
    }

    if (pid == 0) {
        close(mfd);
        (void)setsid();
        int sfd = open(pts_path, O_RDWR);
        if (sfd < 0)
            _exit(10);
        (void)ioctl(sfd, TIOCSCTTY, 0);
        dup2(sfd, STDIN_FILENO);
        dup2(sfd, STDOUT_FILENO);
        dup2(sfd, STDERR_FILENO);
        if (sfd > STDERR_FILENO)
            close(sfd);

        if (chdir("/") != 0)
            _exit(11);
        char *const argv[] = { "/bin/tsh", NULL };
        char *const envp[] = {
            "PATH=/bin:/usr/bin:/sbin",
            "HOME=/tmp/tsh_test_home",
            "TERM=xterm",
            NULL
        };
        execve("/bin/tsh", argv, envp);
        _exit(127);
    }

    char acc[4096];
    size_t acc_len = 0;
    acc[0] = '\0';
    int ok = 1;

    int fail_step = 0;
    if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "$ ", 4000)) {
        ok = 0; fail_step = 1;
    }

    /* A redraw starts with CR and may echo both command and prompt. Require
     * a fresh line for the executed command output and the next prompt. */
    const char *next_prompt = "\ntsukasa:/$ ";
    /* 1. Verify ~/.tshrc was sourced */
    if (ok) {
        acc_len = 0; acc[0] = '\0';
        write(mfd, "echo rc=$RC_LOADED\n", 19);
        if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "\nrc=yes\r", 3000) ||
            !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
            ok = 0; fail_step = 2;
        }
    }

    /* 2. Verify Tab completion: LCP ("ec\t" -> "echo") and unique ("unali\t" -> "unalias ") */
    if (ok) {
        acc_len = 0; acc[0] = '\0';
        write(mfd, "ec\t", 3);
        if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "echo", 3000)) {
            ok = 0; fail_step = 3;
        }
        if (ok) {
            write(mfd, " tab_ok\n", 8);
            if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "\ntab_ok\r", 3000) ||
                !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
                ok = 0; fail_step = 4;
            }
        }
    }

    /* 2b. Verify unique command & file-path Tab completion */
    if (ok) {
        int ufd = open("/tmp/tsh_test_home/tab_unique_file.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (ufd >= 0) close(ufd);

        acc_len = 0; acc[0] = '\0';
        write(mfd, "unali\t", 6);
        if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "unalias ", 3000)) {
            ok = 0; fail_step = 10;
        }
        if (ok) {
            write(mfd, "\x03", 1); /* Ctrl+C clear line */
            if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
                ok = 0; fail_step = 11;
            }
        }
        if (ok) {
            acc_len = 0; acc[0] = '\0';
            write(mfd, "echo /tmp/tsh_test_home/tab_u\t", 30);
            if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "tab_unique_file.txt ", 3000)) {
                ok = 0; fail_step = 12;
            } else {
                write(mfd, "\n", 1);
                if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "\n/tmp/tsh_test_home/tab_unique_file.txt\r", 3000) ||
                    !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
                    ok = 0; fail_step = 13;
                }
            }
        }
        unlink("/tmp/tsh_test_home/tab_unique_file.txt");
    }

    /* 2c. Verify Ctrl+R incremental reverse history search */
    if (ok) {
        acc_len = 0; acc[0] = '\0';
        write(mfd, "\x12tab_ok\n", 8);
        if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "\ntab_ok\r", 3000) ||
            !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
            ok = 0; fail_step = 14;
        }
    }

    /* 3. Verify line editing: Ctrl+A + insert prefix + Ctrl+E */
    if (ok) {
        acc_len = 0; acc[0] = '\0';
        write(mfd, "le_ok", 5);
        write(mfd, "\x01", 1);          /* Ctrl+A (Home) */
        write(mfd, "echo ", 5);
        write(mfd, "\x05\n", 2);        /* Ctrl+E (End) + Enter */
        if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "\nle_ok\r", 3000) ||
            !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
            ok = 0; fail_step = 5;
        }
    }

    /* 4. Verify Ctrl+Z (SIGTSTP) stops foreground job, jobs lists it, fg resumes, Ctrl+C kills */
    if (ok) {
        acc_len = 0; acc[0] = '\0';
        write(mfd, "/bin/cat\n", 9);
        usleep(120000);
        write(mfd, "\x1a", 1);          /* Ctrl+Z -> SIGTSTP */
        if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "Stopped", 4000) ||
            !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 4000)) {
            ok = 0; fail_step = 6;
        }
        if (ok) {
            acc_len = 0; acc[0] = '\0';
            write(mfd, "jobs\n", 5);
            if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "Stopped", 3000) ||
                !pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 3000)) {
                ok = 0; fail_step = 7;
            }
        }
        if (ok) {
            acc_len = 0; acc[0] = '\0';
            write(mfd, "fg\n", 3);
            if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, "/bin/cat", 3000)) {
                ok = 0; fail_step = 8;
            }
            usleep(80000);
            write(mfd, "\x03", 1);      /* Ctrl+C -> SIGINT to resumed job */
            if (!pty_wait_for(mfd, acc, sizeof(acc), &acc_len, next_prompt, 4000)) {
                ok = 0; fail_step = 9;
            }
        }
    }

    /* 5. Clean exit and verify ~/.tsh_history persisted */
    if (ok) {
        write(mfd, "exit 0\n", 7);
    } else {
        dprintf(1, "[DBG] pty fail_step=%d acc='%s'\n", fail_step, acc);
        kill(pid, SIGKILL);
    }

    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    close(mfd);

    if (ok && (!WIFEXITED(st) || WEXITSTATUS(st) != 0))
        ok = 0;

    if (ok) {
        int hfd = open("/tmp/tsh_test_home/.tsh_history", O_RDONLY);
        char hbuf[512];
        ssize_t hn = (hfd >= 0) ? read(hfd, hbuf, sizeof(hbuf) - 1) : 0;
        if (hfd >= 0) close(hfd);
        if (hn <= 0) {
            ok = 0;
        } else {
            hbuf[hn] = '\0';
            if (!strstr(hbuf, "echo tab_ok"))
                ok = 0;
        }
    }

    unlink("/tmp/tsh_test_home/.tshrc");
    unlink("/tmp/tsh_test_home/.tsh_history");
    unlink("/tmp/tsh_test_home/tab_unique_file.txt");
    rmdir("/tmp/tsh_test_home");

    if (!ok) {
        TSK_TEST_FAIL("tsh", "pty_job_control_tab", "interactive PTY / Ctrl+Z / fg / Tab failed");
        return 1;
    }
    TSK_TEST_PASS("tsh", "pty_job_control_tab");
    return 0;
}

static int test_uname(void)
{
    char out[512], err[128], expected[512];
    int rc = -1;
    struct utsname info;
    memset(&info, 0xff, sizeof(info));
    if (uname(NULL) != -1 || errno != EFAULT || uname(&info) != 0 ||
        memcmp(info.sysname, "Tsukasa", 8) || memcmp(info.machine, "x86_64", 7) ||
        !info.release[0] || !info.version[0] || info.domainname[64] != 0 ||
        info.nodename[64] || info.release[64] || info.version[64]) {
        TSK_TEST_FAIL("tsh", "uname", "unexpected kernel identity or errno");
        return 1;
    }
    snprintf(expected, sizeof(expected), "%s %s %s %s %s GNU/%s\n",
             info.sysname, info.nodename, info.release, info.version, info.machine, info.sysname);
    if (run_tsh_capture("/bin/uname -a", out, sizeof(out), err, sizeof(err), &rc) != 0 ||
        rc != 0 || strcmp(out, expected) != 0 || err[0]) {
        TSK_TEST_FAIL("tsh", "uname", "uname -a differs from kernel identity");
        return 1;
    }
    TSK_TEST_PASS("tsh", "uname");
    return 0;
}

int main(void)
{
    int passed = 0;
    int total = 8;

    if (test_uname() == 0) passed++;

    if (test_expansions() == 0) passed++;
    if (test_quoting_arith_cmdsub() == 0) passed++;
    if (test_globbing() == 0) passed++;
    if (test_pipelines_redirs_heredocs() == 0) passed++;
    if (test_control_flow_and_funcs() == 0) passed++;
    if (test_builtins_traps_and_bg() == 0) passed++;
    if (test_interactive_pty_job_control_and_tab() == 0) passed++;

    total++;
    if (test_path_components() == 0) passed++;

    TSK_TEST_DONE("tsh", passed, total);

    int tools = 0;
    if (test_symbolic_links() == 0) tools++;
    if (test_long_listing() == 0) tools++;
    if (test_large_listing() == 0) tools++;
    TSK_TEST_DONE("coreutils", tools, 3);
    return (passed == total && tools == 3) ? 0 : 1;
}

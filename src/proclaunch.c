#include "proclaunch.h"

#include <stddef.h>

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Число символов, необходимых для одного аргумента в командной строке Windows. */
static size_t quoted_arg_length(const char *arg)
{
    size_t n = 2; /* открывающая и закрывающая кавычки */
    size_t slashes = 0;
    const unsigned char *p = (const unsigned char *)arg;

    while (*p) {
        if (*p == '\\') {
            ++slashes;
        } else if (*p == '"') {
            n += slashes * 2 + 2;
            slashes = 0;
        } else {
            n += slashes + 1;
            slashes = 0;
        }
        ++p;
    }
    n += slashes * 2;
    return n;
}

static char *append_quoted_arg(char *dst, const char *arg)
{
    size_t slashes = 0;
    const unsigned char *p = (const unsigned char *)arg;

    *dst++ = '"';
    while (*p) {
        if (*p == '\\') {
            ++slashes;
        } else if (*p == '"') {
            size_t i;
            for (i = 0; i < slashes * 2 + 1; ++i) *dst++ = '\\';
            *dst++ = '"';
            slashes = 0;
        } else {
            size_t i;
            for (i = 0; i < slashes; ++i) *dst++ = '\\';
            *dst++ = (char)*p;
            slashes = 0;
        }
        ++p;
    }
    {
        size_t i;
        for (i = 0; i < slashes * 2; ++i) *dst++ = '\\';
    }
    *dst++ = '"';
    return dst;
}

static char *make_command_line(const char *const argv[])
{
    size_t total = 1; /* завершающий ноль */
    size_t i;
    char *cmd, *out;

    if (!argv || !argv[0]) return NULL;
    for (i = 0; argv[i]; ++i) {
        size_t len = quoted_arg_length(argv[i]);
        if (total > SIZE_MAX - len - 1) return NULL;
        total += len + 1; /* пробел между аргументами */
    }

    cmd = (char *)malloc(total);
    if (!cmd) return NULL;

    out = cmd;
    for (i = 0; argv[i]; ++i) {
        if (i != 0) *out++ = ' ';
        out = append_quoted_arg(out, argv[i]);
    }
    *out = '\0';
    return cmd;
}

int pl_start(const char *const argv[], pl_process *proc)
{
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    char *cmd;

    if (!argv || !argv[0] || !proc) return -1;
    cmd = make_command_line(argv);
    if (!cmd) return -1;

    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);

    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        free(cmd);
        return -1;
    }

    free(cmd);
    CloseHandle(pi.hThread);
    proc->handle = (intptr_t)pi.hProcess;
    proc->pid = (long)pi.dwProcessId;
    return 0;
}

static int collect_process(pl_process *proc, int *exit_code)
{
    DWORD code;
    HANDLE process_handle;

    if (!proc || !exit_code || proc->handle == 0) return -1;
    process_handle = (HANDLE)proc->handle;
    if (!GetExitCodeProcess(process_handle, &code)) return -1;

    *exit_code = (int)code;
    CloseHandle(process_handle);
    proc->handle = 0;
    proc->pid = 0;
    return 1;
}

int pl_wait(pl_process *proc, int *exit_code)
{
    HANDLE h;
    DWORD result;

    if (!proc || !exit_code || proc->handle == 0) return -1;
    h = (HANDLE)proc->handle;
    result = WaitForSingleObject(h, INFINITE);
    if (result != WAIT_OBJECT_0) return -1;
    return collect_process(proc, exit_code);
}

int pl_poll(pl_process *proc, int *exit_code)
{
    HANDLE h;
    DWORD result;

    if (!proc || !exit_code || proc->handle == 0) return -1;
    h = (HANDLE)proc->handle;
    result = WaitForSingleObject(h, 0);
    if (result == WAIT_TIMEOUT) return 0;
    if (result != WAIT_OBJECT_0) return -1;
    return collect_process(proc, exit_code);
}

#else

#include <errno.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

int pl_start(const char *const argv[], pl_process *proc)
{
    pid_t pid;
    int error;

    if (!argv || !argv[0] || !proc) return -1;
    error = posix_spawnp(&pid, argv[0], NULL, NULL, (char *const *)argv, environ);
    if (error != 0) return -1;

    proc->pid


= (long)pid;
    proc->handle = 0;
    return 0;
}

static int collect_status(pl_process *proc, int status, int *exit_code)
{
    if (WIFEXITED(status)) {
        *exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        *exit_code = 128 + WTERMSIG(status);
    } else {
        return -1;
    }
    proc->pid = 0;
    proc->handle = 0;
    return 1;
}

int pl_wait(pl_process *proc, int *exit_code)
{
    int status;
    pid_t result;

    if (!proc || !exit_code || proc->pid <= 0) return -1;
    do {
        result = waitpid((pid_t)proc->pid, &status, 0);
    } while (result < 0 && errno == EINTR);

    if (result < 0) return -1;
    return collect_status(proc, status, exit_code);
}

int pl_poll(pl_process *proc, int *exit_code)
{
    int status;
    pid_t result;

    if (!proc || !exit_code || proc->pid <= 0) return -1;
    do {
        result = waitpid((pid_t)proc->pid, &status, WNOHANG);
    } while (result < 0 && errno == EINTR);

    if (result < 0) return -1;
    if (result == 0) return 0;
    return collect_status(proc, status, exit_code);
}

#endif
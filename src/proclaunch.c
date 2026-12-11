
#define _POSIX_C_SOURCE 200809L

#include "proclaunch.h"

#include <stdlib.h>
#include <string.h>
#include <errno.h>

#ifdef _WIN32

#include <windows.h>

/* Добавляет один аргумент в командную строку Windows */
static char *put_arg(char *p, const char *s)
{
    size_t slashes = 0;

    *p++ = '"';

    while (*s) {
        if (*s == '\\') {
            slashes++;
        }
        else if (*s == '"') {
            for (size_t i = 0; i < slashes * 2 + 1; i++)
                *p++ = '\\';

            *p++ = '"';
            slashes = 0;
        }
        else {
            for (size_t i = 0; i < slashes; i++)
                *p++ = '\\';

            *p++ = *s;
            slashes = 0;
        }

        s++;
    }

    for (size_t i = 0; i < slashes * 2; i++)
        *p++ = '\\';

    *p++ = '"';

    return p;
}

/* Собирает аргументы в одну командную строку */
static char *make_command(const char *const argv[])
{
    size_t size = 1;

    for (int i = 0; argv[i] != NULL; i++)
        size += strlen(argv[i]) * 2 + 3;

    char *cmd = malloc(size);

    if (!cmd)
        return NULL;

    char *p = cmd;

    for (int i = 0; argv[i] != NULL; i++) {
        if (i > 0)
            *p++ = ' ';

        p = put_arg(p, argv[i]);
    }

    *p = '\0';

    return cmd;
}

/* Запуск процесса Windows */
int pl_start(const char *const argv[], pl_process *proc)
{
    if (!argv || !argv[0] || !proc)
        return -1;

    char *cmd = make_command(argv);

    if (!cmd)
        return -1;

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;

    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));

    si.cb = sizeof(si);

    BOOL ok = CreateProcessA(
        NULL,
        cmd,
        NULL,
        NULL,
        FALSE,
        0,
        NULL,
        NULL,
        &si,
        &pi
    );

    free(cmd);

    if (!ok)
        return -1;

    CloseHandle(pi.hThread);

    proc->handle = (intptr_t)pi.hProcess;
    proc->pid = (long)pi.dwProcessId;

    return 0;
}

/* Ожидание завершения процесса Windows */
int pl_wait(pl_process *proc, int *exit_code)
{
    if (!proc || !exit_code || !proc->handle)
        return -1;

    HANDLE h = (HANDLE)proc->handle;

    if (WaitForSingleObject(h, INFINITE) != WAIT_OBJECT_0)
        return -1;

    DWORD code;

    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h);
        proc->handle = 0;
        return -1;
    }

    *exit_code = (int)code;

    CloseHandle(h);
    proc->handle = 0;
    proc->pid = 0;

    return 0;
}

/* Проверка завершения процесса без ожидания */
int pl_poll(pl_process *proc, int *exit_code)
{
    if (!proc || !exit_code || !proc->handle)
        return -1;

    HANDLE h = (HANDLE)proc->handle;

    DWORD result = WaitForSingleObject(h, 0);

    if (result == WAIT_TIMEOUT)
        return 0;

    if (result != WAIT_OBJECT_0)
        return -1;

    DWORD code;

    if (!GetExitCodeProcess(h, &code)) {
        CloseHandle(h);
        proc->handle = 0;
        return -1;
    }

    *exit_code = (int)code;

    CloseHandle(h);
    proc->handle = 0;
    proc->pid = 0;

    return 1;
}

#else

#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>

/* Повторяем waitpid, если системный вызов прервался */
static pid_t wait_retry(pid_t pid, int *status, int options)
{
    pid_t result;

    do {
        result = waitpid(pid, status, options);
    } while (result == -1 && errno == EINTR);

    return result;
}

/* Запуск процесса Linux */
int pl_start(const char *const argv[], pl_process *proc)
{
    if (!argv || !argv[0] || !proc)
        return -1;

    int fd[2];

    if (pipe(fd) == -1)
        return -1;

    /* Закрываем канал автоматически при успешном exec */
    if (fcntl(fd[1], F_SETFD, FD_CLOEXEC) == -1) {
        close(fd[0]);
        close(fd[1]);
        return -1;
    }

    pid_t pid = fork();

    if (pid == -1) {
        close(fd[0]);
        close(fd[1]);
        return -1;
    }

    if (pid == 0) {
        /* Дочерний процесс */
        close(fd[0]);

        execvp(argv[0], (char *const *)argv);

        /* Если execvp не смог запустить программу */
        int error = errno;

        write(fd[1], &error, sizeof(error));

        close(fd[1]);
        _exit(127);
    }

    /* Родительский процесс */
    close(fd[1]);

    int error = 0;
    size_t received = 0;

    while (received < sizeof(error)) {
        ssize_t n = read(
            fd[0],
            (char *)&error + received,
            sizeof(error) - received
        );

        if (n == 0)
            break;

        if (n < 0) {
            if (errno == EINTR)
                continue;

            close(fd[0]);
            wait_retry(pid, NULL, 0);
            return -1;
        }

        received += (size_t)n;
    }

    close(fd[0]);

    if (received != 0) {
        wait_retry(pid, NULL, 0);
        errno = error;
        return -1;
    }

    proc->pid = (long)pid;
    proc->handle = 0;

    return 0;
}

/* Ожидание завершения процесса Linux */
int pl_wait(pl_process *proc, int *exit_code)
{
    if (!proc || !exit_code || proc->pid <= 0)
        return -1;

    int status;

    if (wait_retry((pid_t)proc->pid, &status, 0) == -1)
        return -1;

    if (WIFEXITED(status))
        *exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        *exit_code = 128 + WTERMSIG(status);
    else
        return -1;

    proc->pid = 0;

    return 0;
}

/* Проверка завершения процесса без ожидания */
int pl_poll(pl_process *proc, int *exit_code)
{
    if (!proc || !exit_code || proc->pid <= 0)
        return -1;

    int status;

    pid_t result = wait_retry(
        (pid_t)proc->pid,
        &status,
        WNOHANG
    );

    if (result == -1)
        return -1;

    if (result == 0)
        return 0;

    if (WIFEXITED(status))
        *exit_code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        *exit_code = 128 + WTERMSIG(status);
    else
        return -1;

    proc->pid = 0;

    return 1;
}

#endif

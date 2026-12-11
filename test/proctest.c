#include "proclaunch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>
static void sleep_ms(unsigned int ms) { Sleep(ms); }
#else
#include <time.h>
static void sleep_ms(unsigned int ms)
{
    struct timespec req;
    req.tv_sec = (time_t)(ms / 1000);
    req.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) != 0) { }
}
#endif

static int report(const char *name, int passed)
{
    printf("[%s] %s\n", passed ? " OK " : "FAIL", name);
    return passed ? 0 : 1;
}

int main(int argc, char **argv)
{
    int failures = 0;
    const char *self = argv[0];

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    /* Режим дочернего процесса: вернуть указанный код после задержки. */
    if (argc >= 4 && strcmp(argv[1], "--child") == 0) {
        int code = atoi(argv[2]);
        unsigned int delay = (unsigned int)strtoul(argv[3], NULL, 10);
        sleep_ms(delay);
        return code;
    }

    /* Дочерний режим для проверки передачи аргумента с пробелами и слешем. */
    if (argc == 5 && strcmp(argv[1], "--check-arg") == 0) {
        return strcmp(argv[4], "hello big world\\") == 0 ? 0 : 91;
    }

    /* 1. Проверка фонового запуска через pl_poll. */
    {
        const char *args[] = { self, "--child", "42", "1000", NULL };
        pl_process p = { 0, 0 };
        int code = -1, result, iterations = 0;

        if (pl_start(args, &p) == 0) {
            do {
                result = pl_poll(&p, &code);
                if (result == 0) {
                    ++iterations;
                    sleep_ms(100);
                }
            } while (result == 0);
            failures += report("Фоновый запуск и pl_poll", result == 1 && code == 42 && iterations > 3);
        } else {
            failures += report("Фоновый запуск и pl_poll", 0);
        }
    }

    /* 2. Ожидание завершения и код 7. */
    {
        const char *args[] = { self, "--child", "7", "300", NULL };
        pl_process p = { 0, 0 };
        int code = -1;
        int ok = pl_start(args, &p) == 0 && pl_wait(&p, &code) == 1 && code == 7;
        failures += report("pl_wait возвращает код 7", ok);
    }

    /* 3. Передача аргумента со пробелами и завершающим обратным слешем. */
    {
        const char *args[] = { self, "--check-arg", "0", "0", "hello big world\\", NULL };
        pl_process p = { 0, 0 };
        int code = -1;
        int ok = pl_start(args, &p) == 0 && pl_wait(&p, &code) == 1 && code == 0;
        failures += report("Аргумент с пробелами и обратным слешем", ok);
    }

    /* 4. Несуществующая программа должна приводить к ошибке запуска. */
    {
        const char *args[] = { "no_such_program_12345", NULL };
        pl_process p = { 0, 0 };
        failures += report("Ошибка запуска несуществующей программы", pl_start(args, &p) == -1);
    }

        /* 5. Проверка кода возврата с учетом платформы. */
    {
        const char *args[] = { self, "--child", "300", "0", NULL };
        pl_process p = { 0, 0 };
        int requested = 300;
        int expected;
        int code = -1;

#ifdef _WIN32
        expected = requested;
#else
        expected = requested & 0xFF;
#endif

        int ok = pl_start(args, &p) == 0 &&
                 pl_wait(&p, &code) == 1 &&
                 code == expected;

        failures += report("Код возврата с учетом платформы", ok);

        if (ok) {
            printf("    Запрошенный код: %d\n", requested);
            printf("    Фактический код: %d\n", code);
            printf("    Разница: %d\n", requested - code);
        }
    }

    printf("\nИтого: %d ошибок из 5 тестов.\n", failures);
    return failures == 0 ? 0 : 1;
}
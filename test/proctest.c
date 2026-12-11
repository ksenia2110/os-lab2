
#define _POSIX_C_SOURCE 200809L

#include "proclaunch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>

static void sleep_ms(int ms)
{
    Sleep((DWORD)ms);
}

#else
#include <time.h>

static void sleep_ms(int ms)
{
    struct timespec t;

    t.tv_sec = ms / 1000;
    t.tv_nsec = (long)(ms % 1000) * 1000000L;

    nanosleep(&t, NULL);
}

#endif

static int test_number = 0;
static int failed = 0;

/* Вывод результата теста */
static void report(int success, const char *name)
{
    test_number++;

    if (success)
        printf("[ OK ] %s\n", name);
    else {
        printf("[FAIL] %s\n", name);
        failed++;
    }
}

int main(int argc, char *argv[])
{
    const char *self;
    const char *expected = "hello \"big\" world\\";

    pl_process proc;

    int code = -1;
    int result;

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    /* Режим проверки аргумента */
    if (argc >= 2 && strcmp(argv[1], "--argcheck") == 0) {
        if (argc == 3 && strcmp(argv[2], expected) == 0)
            return 0;

        return 1;
    }

    /* Режим дочернего процесса */
    if (argc >= 4 && strcmp(argv[1], "--child") == 0) {
        sleep_ms(atoi(argv[3]));
        return atoi(argv[2]);
    }

    self = argv[0];

    /* Тест 1. Фоновый запуск и проверка pl_poll */
    const char *args1[] = {
        self, "--child", "42", "1000", NULL
    };

    result = pl_start(args1, &proc);

    int iterations = 0;
    int poll_result = 0;

    if (result == 0) {
        while (poll_result == 0) {
            sleep_ms(100);
            iterations++;
            poll_result = pl_poll(&proc, &code);

            if (poll_result == -1)
                break;
        }
    }

    report(
        result == 0 &&
        poll_result == 1 &&
        code == 42 &&
        iterations > 3,
        "Background launch and poll"
    );

    /* Тест 2. Ожидание завершения процесса */
    const char *args2[] = {
        self, "--child", "7", "300", NULL
    };

    result = pl_start(args2, &proc);

    code = -1;

    if (result == 0)
        result = pl_wait(&proc, &code);

    report(
        result == 0 && code == 7,
        "Wait and exit code"
    );

    /* Тест 3. Аргумент с пробелами и кавычками */
    const char *args3[] = {
        self, "--argcheck", expected, NULL
    };

    result = pl_start(args3, &proc);

    code = -1;

    if (result == 0)
        result = pl_wait(&proc, &code);

    report(
        result == 0 && code == 0,
        "Argument with spaces and quotes"
    );

    /* Тест 4. Несуществующая программа */
    const char *args4[] = {
        "no_such_program_12345", NULL
    };

    result = pl_start(args4, &proc);

    report(
        result == -1,
        "Nonexistent program"
    );

    /* Тест 5. Код завершения 300 */
    const char *args5[] = {
        self, "--child", "300", "100", NULL
    };

    result = pl_start(args5, &proc);

    code = -1;

    if (result == 0)
        result = pl_wait(&proc, &code);

#ifdef _WIN32
    report(
        result == 0 && code == 300,
        "Exit code 300"
    );
#else
    report(
        result == 0 && code == 44,
        "Exit code 300"
    );
#endif

    printf("\nTests: %d\n", test_number);
    printf("Failed: %d\n", failed);

    return failed == 0 ? 0 : 1;
}


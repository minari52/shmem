
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <semaphore.h>
#include <signal.h>
#include <string.h>
#include <errno.h>

#define SHM_NAME "/shmnem"
#define SEM_NAME "/shmnem_sem"

struct SharedData {
    pid_t pid;
    int running;
    char msg[128];
};

static volatile sig_atomic_t running = 1;

static void handle_signal(int sig) {
    (void)sig;
    running = 0;
}

static int wait_sem(sem_t *sem) {
    while (sem_wait(sem) == -1) {
        if (errno == EINTR)
            continue;
        return -1;
    }
    return 0;
}

int main(void) {
    int fd = shm_open(SHM_NAME, O_RDONLY, 0666);
    if (fd == -1) {
        perror("shm_open");
        return 1;
    }

    struct SharedData *shared = mmap(
        NULL, sizeof(struct SharedData),
        PROT_READ, MAP_SHARED, fd, 0
    );

    if (shared == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return 1;
    }

    close(fd);

    sem_t *sem = sem_open(SEM_NAME, 0);
    if (sem == SEM_FAILED) {
        perror("sem_open");
        munmap(shared, sizeof(struct SharedData));
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    printf("Получатель запущен. PID: %d\n", (int)getpid());

    while (running) {
        if (wait_sem(sem) == -1) {
            perror("sem_wait");
            break;
        }

        if (!shared->running) {
            sem_post(sem);
            printf("Отправитель завершил работу.\n");
            break;
        }

        char received_msg[128];
        snprintf(received_msg, sizeof(received_msg), "%s", shared->msg);

        sem_post(sem);

        time_t now = time(NULL);
        struct tm current_time;
        localtime_r(&now, &current_time);

        char time_str[32];
        strftime(time_str, sizeof(time_str), "%H:%M:%S", &current_time);

        printf("Время получателя: %s | Мой PID: %d\n",
               time_str, (int)getpid());

        printf("Получено сообщение: %s\n\n", received_msg);

        sleep(1);
    }

    sem_close(sem);
    munmap(shared, sizeof(struct SharedData));

    printf("Получатель завершает работу.\n");

    return 0;
}

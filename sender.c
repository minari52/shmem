
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <time.h>
#include <string.h>
#include <semaphore.h>
#include <signal.h>
#include <errno.h>

#define SHM_NAME "/shmnem"
#define SEM_NAME "/shmnem_sem"
#define LOCK_FILE "sender.lock"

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
    // Блокируем запуск второго отправителя
    int lock_fd = open(LOCK_FILE, O_CREAT | O_RDWR, 0666);
    if (lock_fd == -1) {
        perror("open");
        return 1;
    }

    if (flock(lock_fd, LOCK_EX | LOCK_NB) == -1) {
        if (errno == EWOULDBLOCK || errno == EAGAIN)
            printf("Передающая программа уже запущена!\n");
        else
            perror("flock");

        close(lock_fd);
        return 1;
    }

    printf("Отправитель запущен. PID: %d\n", (int)getpid());

    // Очищаем объекты предыдущего запуска.
    // Перед новым запуском старые получатели должны завершиться.
    shm_unlink(SHM_NAME);
    sem_unlink(SEM_NAME);

    int fd = shm_open(SHM_NAME, O_CREAT | O_EXCL | O_RDWR, 0666);
    if (fd == -1) {
        perror("shm_open");
        close(lock_fd);
        return 1;
    }

    if (ftruncate(fd, sizeof(struct SharedData)) == -1) {
        perror("ftruncate");
        close(fd);
        shm_unlink(SHM_NAME);
        close(lock_fd);
        return 1;
    }

    struct SharedData *shared = mmap(
        NULL, sizeof(struct SharedData),
        PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0
    );

    if (shared == MAP_FAILED) {
        perror("mmap");
        close(fd);
        shm_unlink(SHM_NAME);
        close(lock_fd);
        return 1;
    }

    close(fd);

    sem_t *sem = sem_open(SEM_NAME, O_CREAT | O_EXCL, 0666, 1);
    if (sem == SEM_FAILED) {
        perror("sem_open");
        munmap(shared, sizeof(struct SharedData));
        shm_unlink(SHM_NAME);
        close(lock_fd);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_signal;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    shared->running = 1;

    while (running) {
        time_t now = time(NULL);
        struct tm current_time;
        localtime_r(&now, &current_time);

        char time_str[32];
        char output[128];

        strftime(time_str, sizeof(time_str), "%H:%M:%S", &current_time);

        if (wait_sem(sem) == -1) {
            perror("sem_wait");
            break;
        }

        if (!running) {
            sem_post(sem);
            break;
        }

        shared->pid = getpid();

        snprintf(
            shared->msg,
            sizeof(shared->msg),
            "Время: %s | PID отправителя: %d",
            time_str,
            (int)shared->pid
        );

        snprintf(output, sizeof(output), "%s", shared->msg);

        sem_post(sem);

        printf("Отправлено: %s\n", output);
        sleep(1);
    }

    // Сообщаем получателям о завершении
    if (wait_sem(sem) == 0) {
        shared->running = 0;
        sem_post(sem);
    }

    printf("\nОтправитель завершает работу.\n");

    sem_close(sem);
    munmap(shared, sizeof(struct SharedData));
    close(lock_fd);

    return 0;
}

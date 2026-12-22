#include "header.h"

#define MAX_THREADS 64
#define MAX_EXTS 100

char root_path[1024];
int num_threads = 1;

long total_files = 0;
long total_dirs = 0;
long long total_bytes = 0;

char ext_names[MAX_EXTS][32];
long ext_counts[MAX_EXTS];
int num_exts = 0;

sem_t lock_totals;
sem_t lock_exts;

void count_extension(const char *name) {
    const char *ext = strrchr(name, '.');
    if (ext == NULL || ext == name) {
        ext = "(sem extensao)";
    }

    sem_wait(&lock_exts);

    int i;
    for (i = 0; i < num_exts; i++) {
        if (strcmp(ext_names[i], ext) == 0) {
            break;
        }
    }

    if (i < num_exts) {
        ext_counts[i]++;
    } else if (num_exts < MAX_EXTS) {
        snprintf(ext_names[i], sizeof(ext_names[i]), "%s", ext);
        ext_counts[i] = 1;
        num_exts++;
    }

    sem_post(&lock_exts);
}

void analyze(const char *path, const char *name) {
    struct stat info;

    if (lstat(path, &info) < 0) {
        perror(path);
        return;
    }

    if (S_ISREG(info.st_mode)) {
        sem_wait(&lock_totals);
        total_files++;
        total_bytes += info.st_size;
        sem_post(&lock_totals);

        count_extension(name);
        return;
    }

    if (!S_ISDIR(info.st_mode)) {
        return;
    }

    sem_wait(&lock_totals);
    total_dirs++;
    sem_post(&lock_totals);

    DIR *dir = opendir(path);
    if (dir == NULL) {
        perror(path);
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char next[2048];
        snprintf(next, sizeof(next), "%s/%s", path, entry->d_name);
        analyze(next, entry->d_name);
    }

    if (closedir(dir) < 0) {
        perror("closedir");
    }
}

void *worker_thread(void *arg) {
    int my_id = *(int *)arg;

    DIR *dir = opendir(root_path);
    if (dir == NULL) {
        perror(root_path);
        return NULL;
    }

    struct dirent *entry;
    int i = 0;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (i % num_threads == my_id) {
            char path[2048];
            snprintf(path, sizeof(path), "%s/%s", root_path, entry->d_name);
            analyze(path, entry->d_name);
        }
        i++;
    }

    if (closedir(dir) < 0) {
        perror("closedir");
    }
    return NULL;
}

void builtin_indexer(CMD *cmd) {
    if (cmd->argv[1] == NULL) {
        printf("Uso correto: indexer <diretoria> [-t num_threads]\n");
        return;
    }

    int n = 1;
    if (cmd->argv[2] != NULL) {
        if (strcmp(cmd->argv[2], "-t") != 0 || cmd->argv[3] == NULL) {
            printf("Uso correto: indexer <diretoria> [-t num_threads]\n");
            return;
        }
        n = atoi(cmd->argv[3]);
        if (n < 1 || n > MAX_THREADS) {
            printf("Erro: o numero de threads deve estar entre 1 e %d.\n", MAX_THREADS);
            return;
        }
    }

    struct stat info;
    if (stat(cmd->argv[1], &info) < 0) {
        perror(cmd->argv[1]);
        return;
    }
    if (!S_ISDIR(info.st_mode)) {
        printf("Erro: %s nao e uma diretoria.\n", cmd->argv[1]);
        return;
    }

    snprintf(root_path, sizeof(root_path), "%s", cmd->argv[1]);
    num_threads = n;
    total_files = 0;
    total_dirs = 0;
    total_bytes = 0;
    num_exts = 0;

    if (sem_init(&lock_totals, 0, 1) < 0) {
        perror("sem_init");
        return;
    }
    if (sem_init(&lock_exts, 0, 1) < 0) {
        perror("sem_init");
        if (sem_destroy(&lock_totals) < 0) {
            perror("sem_destroy");
        }
        return;
    }

    pthread_t threads[MAX_THREADS];
    int ids[MAX_THREADS];
    int created = 0;

    for (int i = 0; i < num_threads; i++) {
        ids[i] = i;
        if (pthread_create(&threads[i], NULL, worker_thread, &ids[i]) != 0) {
            perror("pthread_create");
            break;
        }
        created++;
    }

    for (int i = 0; i < created; i++) {
        if (pthread_join(threads[i], NULL) != 0) {
            perror("pthread_join");
        }
    }

    if (sem_destroy(&lock_totals) < 0) {
        perror("sem_destroy");
    }
    if (sem_destroy(&lock_exts) < 0) {
        perror("sem_destroy");
    }

    printf("Pasta:     %s (%d threads)\n", root_path, num_threads);
    printf("Ficheiros: %ld\n", total_files);
    printf("Pastas:    %ld\n", total_dirs);
    printf("Bytes:     %lld\n", total_bytes);
    printf("Por extensao:\n");
    for (int i = 0; i < num_exts; i++) {
        printf("  %-16s %ld\n", ext_names[i], ext_counts[i]);
    }
}

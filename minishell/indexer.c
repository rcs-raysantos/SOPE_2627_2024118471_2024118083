#include "header.h"

#define MAX_THREADS 64
#define MAX_EXTS 100

char root_path[1024];      /* pasta pedida pelo utilizador */
int num_threads = 1;       /* número de threads de trabalho */

long total_files = 0;      /* número de ficheiros */
long total_dirs = 0;       /* número de pastas */
long long total_bytes = 0; /* soma dos tamanhos */

char ext_names[MAX_EXTS][32]; /* ex.: ".c", ".h" */
long ext_counts[MAX_EXTS];    /* quantos ficheiros de cada */
int num_exts = 0;             /* quantas extensões diferentes já vimos */

sem_t lock_totals;  /* protege total_files, total_dirs e total_bytes */
sem_t lock_exts;    /* protege ext_names, ext_counts e num_exts */

pthread_t manager_id;      /* thread gestora (background) */
int indexer_running = 0;   /* 1 = já foi lançado um indexer */

/* Soma 1 à extensão deste ficheiro */
void count_extension(const char *name) {
    const char *ext = strrchr(name, '.');   /* último '.' do nome */
    if (ext == NULL || ext == name) {       /* sem ponto, ou ficheiro oculto (".bashrc") */
        ext = "(sem extensao)";
    }

    sem_wait(&lock_exts);                   /* entrar na secção crítica */

    int i;
    for (i = 0; i < num_exts; i++) {        /* já existe na tabela? */
        if (strcmp(ext_names[i], ext) == 0) {
            break;
        }
    }

    if (i < num_exts) {
        ext_counts[i]++;                    /* sim: soma 1 */
    } else if (num_exts < MAX_EXTS) {       /* não: acrescenta no fim */
        snprintf(ext_names[i], sizeof(ext_names[i]), "%s", ext);
        ext_counts[i] = 1;
        num_exts++;
    }

    sem_post(&lock_exts);                   /* sair da secção crítica */
}

/* Analisa um caminho: se for ficheiro conta-o; se for pasta conta-a e entra nela */
void analyze(const char *path, const char *name) {
    struct stat info;

    /* lstat = stat que não segue atalhos (evita ciclos infinitos) */
    if (lstat(path, &info) < 0) {
        perror(path);
        return;
    }

    if (S_ISREG(info.st_mode)) {          /* é um ficheiro */
        sem_wait(&lock_totals);
        total_files++;
        total_bytes += info.st_size;
        sem_post(&lock_totals);

        count_extension(name);
        return;
    }

    if (!S_ISDIR(info.st_mode)) {         /* nem ficheiro nem pasta: ignora */
        return;
    }

    sem_wait(&lock_totals);               /* é uma pasta */
    total_dirs++;
    sem_post(&lock_totals);

    DIR *dir = opendir(path);
    if (dir == NULL) {
        perror(path);
        return;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        /* saltar "." (a própria pasta) e ".." (a pasta de cima) */
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        char next[2048];
        snprintf(next, sizeof(next), "%s/%s", path, entry->d_name);
        analyze(next, entry->d_name);     /* recursão */
    }

        if (closedir(dir) < 0) {
        perror("closedir");
    }
}

/* Thread de trabalho: trata as entradas da pasta raiz que lhe pertencem */
void *worker_thread(void *arg) {
    int my_id = *(int *)arg;   /* o número desta thread: 0, 1, 2... */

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
        if (i % num_threads == my_id) {        /* esta entrada é minha */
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

/* Thread gestora: cria as N threads, espera por elas e mostra o relatório.
   Corre em background, por isso a shell não fica à espera. */
void *manager_thread(void *arg) {
    (void)arg;

    /* criar os semáforos (1 = trinco começa aberto) */
    if (sem_init(&lock_totals, 0, 1) < 0) {
        perror("sem_init");
        return NULL;
    }
    if (sem_init(&lock_exts, 0, 1) < 0) {
        perror("sem_init");
        sem_destroy(&lock_totals);
        return NULL;
    }

    /* criar as N threads e esperar que todas acabem */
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
        pthread_join(threads[i], NULL);
    }

    sem_destroy(&lock_totals);
    sem_destroy(&lock_exts);

    /* relatório consolidado */
    printf("\n========== Relatorio do indexer ==========\n");
    printf("Pasta:     %s (%d threads)\n", root_path, num_threads);
    printf("Ficheiros: %ld\n", total_files);
    printf("Pastas:    %ld\n", total_dirs);
    printf("Bytes:     %lld\n", total_bytes);
    printf("Por extensao:\n");
    for (int i = 0; i < num_exts; i++) {
        printf("  %-16s %ld\n", ext_names[i], ext_counts[i]);
    }
    printf("==========================================\n");
    fflush(stdout);
    return NULL;
}

/* Espera que o indexer anterior acabe (antes de um novo e no exit) */
void indexer_wait(void) {
    if (indexer_running) {
        pthread_join(manager_id, NULL);
        indexer_running = 0;
    }
}

void builtin_indexer(CMD *cmd) {
    /* 1. tem de haver uma pasta */
    if (cmd->argv[1] == NULL) {
        printf("Uso correto: indexer <diretoria> [-t num_threads]\n");
        return;
    }

    /* 2. ler o -t (opcional) */
    int n = 1;
    if (cmd->argv[2] != NULL) {
        if (strcmp(cmd->argv[2], "-t") != 0 || cmd->argv[3] == NULL) {
            printf("Uso correto: indexer <diretoria> [-t num_threads]\n");
            return;
        }
        n = atoi(cmd->argv[3]);   /* converte texto em número ("4" -> 4) */
        if (n < 1 || n > MAX_THREADS) {
            printf("Erro: o numero de threads deve estar entre 1 e %d.\n", MAX_THREADS);
            return;
        }
    }

    /* 3. a pasta existe e é uma diretoria? */
    struct stat info;
    if (stat(cmd->argv[1], &info) < 0) {
        perror(cmd->argv[1]);     /* ex.: "xpto: No such file or directory" */
        return;
    }
    if (!S_ISDIR(info.st_mode)) {
        printf("Erro: %s nao e uma diretoria.\n", cmd->argv[1]);
        return;
    }

    /* 4. se ainda houver um indexer a correr, espera que acabe
          (os dois usariam as mesmas variáveis globais) */
    indexer_wait();

    /* 5. guardar os dados e pôr os contadores a zero */
    snprintf(root_path, sizeof(root_path), "%s", cmd->argv[1]);
    num_threads = n;
    total_files = 0;
    total_dirs = 0;
    total_bytes = 0;
    num_exts = 0;

    /* 6. lançar a thread gestora e voltar logo ao prompt */
    if (pthread_create(&manager_id, NULL, manager_thread, NULL) != 0) {
        perror("pthread_create");
        return;
    }
    indexer_running = 1;

    printf("[indexer a correr em background com %d thread(s)]\n", n);
}

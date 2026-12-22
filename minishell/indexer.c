#include "header.h"

#define MAX_THREADS 64
#define MAX_EXTS 100

char ext_names[MAX_EXTS][32]; /* ex.: ".c", ".h" */
long ext_counts[MAX_EXTS];    /* quantos ficheiros de cada */
int num_exts = 0;             /* quantas extensões diferentes já vimos */
char root_path[1024];   /* pasta pedida pelo utilizador */
int num_threads = 1;    /* número de threads de trabalho */
long total_files = 0;      /* número de ficheiros */
long total_dirs = 0;       /* número de pastas */
long long total_bytes = 0; /* soma dos tamanhos */

/* Soma 1 à extensão deste ficheiro */
void count_extension(const char *name) {
    const char *ext = strrchr(name, '.');   /* último '.' do nome */
    if (ext == NULL || ext == name) {       /* sem ponto, ou ficheiro oculto (".bashrc") */
        ext = "(sem extensao)";
    }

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
}

/* Analisa um caminho: se for ficheiro conta-o; se for pasta conta-a e entra nela */
void analyze(const char *path, const char *name) {
    count_extension(name);
    struct stat info;

    /* lstat = stat que não segue atalhos (evita ciclos infinitos) */
    if (lstat(path, &info) < 0) {
        perror(path);
        return;
    }

    if (S_ISREG(info.st_mode)) {          /* é um ficheiro */
        total_files++;
        total_bytes += info.st_size;
        return;
    }

    if (!S_ISDIR(info.st_mode)) {         /* nem ficheiro nem pasta: ignora */
        return;
    }

    total_dirs++;                         /* é uma pasta */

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

    closedir(dir);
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

    /* guardar para os próximos passos */
    snprintf(root_path, sizeof(root_path), "%s", cmd->argv[1]);
    num_threads = n;

    printf("OK: pasta=%s threads=%d\n", root_path, num_threads);
    total_files = 0;
    total_dirs = 0;
    total_bytes = 0;
    num_exts = 0;

    analyze(root_path, root_path);
    total_dirs--;   /* não contar a própria pasta raiz */

    printf("Ficheiros: %ld\n", total_files);
    printf("Pastas:    %ld\n", total_dirs);
    printf("Bytes:     %lld\n", total_bytes);
    printf("Por extensao:\n");
    for (int i = 0; i < num_exts; i++) {
        printf("  %-16s %ld\n", ext_names[i], ext_counts[i]);
    }
}

#include "header.h"

TAREFA buffer[TAM_BUFFER]; 

int pos_escrever = 0;
int pos_ler = 0;

sem_t trinco;
sem_t pode_produzir;
sem_t pode_consumir;

char *pasta_origem_inicial;
static char *pasta_destino_inicial;
static int total_consumidores;

/** @brief Produtor coloca uma tarefa no buffer */
static void colocar_no_buffer(const char *origem, const char *destino, int fim) {
    TAREFA nova;
    nova.caminho_origem = origem ? strdup(origem) : NULL;
    nova.caminho_destino = destino ? strdup(destino) : NULL;
    nova.fim = fim;

    sem_wait(&pode_produzir); /* esperar(pode_prod) */
    sem_wait(&trinco);        /* fechar(trinco)     */

    buffer[pos_escrever] = nova;
    pos_escrever = (pos_escrever + 1) % TAM_BUFFER;

    sem_post(&trinco);        /* abrir(trinco)      */
    sem_post(&pode_consumir); /* assinalar(pode_cons) */
}

/** @brief Consumidor retira uma tarefa do buffer */
TAREFA retirar_do_buffer(void) {
    TAREFA item;

    sem_wait(&pode_consumir);
    sem_wait(&trinco);

    item = buffer[pos_ler];
    pos_ler = (pos_ler + 1) % TAM_BUFFER;

    sem_post(&trinco);
    sem_post(&pode_produzir); 

    return item;
}

void percorrer_pastas(const char *origem_atual, const char *destino_atual) {
    DIR *pasta = opendir(origem_atual);
    if (pasta == NULL) {
        perror(origem_atual);
        return;
    }

    //cria a pasta no destino e se ja existir, segue em frente
    if (mkdir(destino_atual, 0755) < 0 && errno != EEXIST) {
        perror("mkdir");
        closedir(pasta);
        return;
    }

    struct dirent *item; //caixinha do Linux com o nome de cada ficheiro da pasta 
    while ((item = readdir(pasta)) != NULL) {

        //ignora as pastas especiais ("." e "..")
        if (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0) {
            continue;
        }

        char prox_origem[1024];
        char prox_destino[1024];
        snprintf(prox_origem, sizeof(prox_origem), "%s/%s", origem_atual, item->d_name);
        snprintf(prox_destino, sizeof(prox_destino), "%s/%s", destino_atual, item->d_name);

        if (item->d_type == DT_DIR) {
            //se for subpasta abre tbm
            percorrer_pastas(prox_origem, prox_destino);
        } else if (item->d_type == DT_REG) {
            //colcoca a pasta no buffer para ser consumida
            colocar_no_buffer(prox_origem, prox_destino, 0);
        }
    }
    if (closedir(pasta) < 0) {
        perror("closedir");
    }
}

void *thread_produtora(void *arg) {
    (void)arg;

    //procura todos os ficheiros e coloca no buffer
    percorrer_pastas(pasta_origem_inicial, pasta_destino_inicial);

    //envia um aviso (fim = 1) para cada thread consumidora terminar
    for (int i = 0; i < total_consumidores; i++) {
        colocar_no_buffer(NULL, NULL, 1);
    }

    return NULL;
}

void copiar_ficheiro(const char *origem, const char *destino) {
    int fd_origem = open(origem, O_RDONLY);
    if (fd_origem < 0) {
        perror(origem);
        return;
    }

    int fd_destino = open(destino, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd_destino < 0) {
        perror(destino);
        close(fd_origem);
        return;
    }

    char bloco[4096];
    ssize_t bytes_lidos;

    while ((bytes_lidos = read(fd_origem, bloco, sizeof(bloco))) > 0) {
        if (write(fd_destino, bloco, (size_t)bytes_lidos) < 0) {
            perror("write");
            break;
        }
    }

    if (bytes_lidos < 0) {
        perror("read");
    }
    if (close(fd_origem) < 0) {
        perror("close");
    }
    if (close(fd_destino) < 0) {
        perror("close");
    }
}

void *thread_consumidora(void *arg) {
    (void)arg;

    while (1) {
        TAREFA item = retirar_do_buffer();

        //se recebeu (fim = 1), sai do ciclo e termina a thread
        if (item.fim == 1) {
            break;
        }

        //faz a cópia física do ficheiro e liberta a memória dos nomes
        copiar_ficheiro(item.caminho_origem, item.caminho_destino);

        free(item.caminho_origem);
        free(item.caminho_destino);
    }

    return NULL;
}

void builtin_pbackup(CMD *cmd) {
    if (cmd->argv[1] == NULL || cmd->argv[2] == NULL ||
        cmd->argv[3] == NULL || cmd->argv[4] == NULL ||
        strcmp(cmd->argv[3], "-j") != 0) {
        printf("Uso correto: pbackup <origem> <destino> -j <num_threads>\n");
        return;
    }

    int num_threads = atoi(cmd->argv[4]);
    if (num_threads <= 0) {
        printf("Erro: O numero de threads deve ser maior que 0.\n");
        return;
    }
    struct stat info;
    if (stat(cmd->argv[1], &info) < 0) {   /* a origem existe? */
        perror(cmd->argv[1]);
        return;
    }
    if (!S_ISDIR(info.st_mode)) {           /* e é uma pasta? */
        printf("Erro: %s nao e uma diretoria.\n", cmd->argv[1]);
        return;
    }
    pos_escrever = 0;
    pos_ler = 0;
    pasta_origem_inicial = cmd->argv[1];
    pasta_destino_inicial = cmd->argv[2];
    total_consumidores = 0;


    if (sem_init(&trinco, 0, 1) < 0 || //trinco começa aberto (1)
        sem_init(&pode_produzir, 0, TAM_BUFFER) < 0 || //N lugares livres
        sem_init(&pode_consumir, 0, 0) < 0) { //0 itens para ler/consumir
        perror("sem_init");
        return;
    }

    pthread_t id_produtor;
    pthread_t *ids_consumidores = malloc((size_t)num_threads * sizeof(pthread_t));
    if (ids_consumidores == NULL) {
        perror("malloc");
        sem_destroy(&trinco);
        sem_destroy(&pode_produzir);
        sem_destroy(&pode_consumir);
        return;
    }

    int criadas = 0;
    for (int i = 0; i < num_threads; i++) {
        if (pthread_create(&ids_consumidores[i], NULL, thread_consumidora, NULL) != 0) { //N threads consumidoras
            perror("pthread_create");
            break;
        }
        criadas++;
    }

    if (criadas == 0) {
        printf("Erro: Nenhuma thread consumidora foi criada.\n");
        free(ids_consumidores);
        sem_destroy(&trinco);
        sem_destroy(&pode_produzir);
        sem_destroy(&pode_consumir);
        return;
    }
    total_consumidores = criadas;

    int erro =0;

    if (pthread_create(&id_produtor, NULL, thread_produtora, NULL) != 0) {
        perror("pthread_create");
        erro = 1;
        for (int i = 0; i < criadas; i++) colocar_no_buffer(NULL, NULL, 1);
    } else {
        pthread_join(id_produtor, NULL); //espera a thread produtora terminar
    }
    for (int i = 0; i < criadas; i++) {
        pthread_join(ids_consumidores[i], NULL); //espera as threads consumidoras terminarem
    }

    free(ids_consumidores);
    sem_destroy(&trinco);
    sem_destroy(&pode_produzir);
    sem_destroy(&pode_consumir);

    if (erro) {
        printf("Erro: Falha na execução do backup.\n");
        return;

    } else { 
            printf(">>>>> Backup concluido!!! <<<<<\n");
    }
}

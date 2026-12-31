/* Envia os sensores do computador ao visor do water cooler Husky Freezy. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <glob.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define VISOR_ID "HID_ID=0003:0000AA88:00008666"
#define TAM_PACOTE 11 /* report ID 0 + 10 bytes */
#define TAM_CAMINHO 512

/* Trocados pelos testes para usar uma árvore de arquivos falsa. */
static const char *raiz_sys = "/sys";
static const char *raiz_proc = "/proc";

struct leitura {
    long cpu_temp, gpu_temp, cpu_uso, mem_uso, placa_temp, gpu_uso, fan_rpm, cpu_watts;
};

/* ---------- leitura de arquivos ---------- */

/* Lê o arquivo como texto, sem a quebra de linha final. */
static bool ler(const char *caminho, char *buf, size_t tam)
{
    int fd = open(caminho, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    ssize_t n = read(fd, buf, tam - 1);
    close(fd);
    if (n < 0)
        return false;
    while (n > 0 && buf[n - 1] == '\n')
        n--;
    buf[n] = '\0';
    return true;
}

static bool ler_num(const char *caminho, long long *valor)
{
    char buf[64], *fim;
    if (!ler(caminho, buf, sizeof buf))
        return false;
    errno = 0;
    *valor = strtoll(buf, &fim, 10);
    return errno == 0 && fim != buf && *fim == '\0';
}

/* Lista os arquivos de /sys que batem com o padrão, em ordem alfabética. */
static size_t listar(const char *padrao, glob_t *g)
{
    char p[TAM_CAMINHO];
    snprintf(p, sizeof p, "%s/%s", raiz_sys, padrao);
    return glob(p, 0, NULL, g) == 0 ? g->gl_pathc : 0;
}

/* Lê um arquivo que fica na mesma pasta de outro. */
static bool ler_vizinho(const char *caminho, const char *nome, char *buf, size_t tam)
{
    char p[TAM_CAMINHO];
    const char *barra = strrchr(caminho, '/');
    snprintf(p, sizeof p, "%.*s/%s", (int)(barra - caminho), caminho, nome);
    return ler(p, buf, tam);
}

static bool driver_gpu(const char *nome)
{
    return !strcmp(nome, "amdgpu") || !strcmp(nome, "nouveau") ||
           !strcmp(nome, "xe") || !strcmp(nome, "i915");
}

/* ---------- sensores: devolvem 0 quando a leitura não existe ---------- */

static long ler_cpu_temp(void)
{
    static const char *const sensores[][2] = {
        {"coretemp", "Package id 0"},
        {"k10temp", "Tctl"},
        {"k10temp", "Tdie"},
        {"zenpower", "Tctl"},
        {"zenpower", "Tdie"},
    };
    glob_t g = {0};
    size_t n = listar("class/hwmon/hwmon*/temp*_label", &g);
    long temp = 0;
    bool achou = false;

    for (size_t s = 0; s < sizeof sensores / sizeof *sensores && !achou; s++) {
        for (size_t i = 0; i < n && !achou; i++) {
            char driver[64], rotulo[64], p[TAM_CAMINHO];
            const char *arq = g.gl_pathv[i];
            long long v;
            if (!ler_vizinho(arq, "name", driver, sizeof driver) ||
                strcmp(driver, sensores[s][0]) ||
                !ler(arq, rotulo, sizeof rotulo) || strcmp(rotulo, sensores[s][1]))
                continue;
            snprintf(p, sizeof p, "%.*sinput", (int)(strlen(arq) - strlen("label")), arq);
            if (ler_num(p, &v)) {
                temp = v / 1000;
                achou = true;
            }
        }
    }
    globfree(&g);
    return temp;
}

static long ler_gpu_temp(void)
{
    glob_t g = {0};
    size_t n = listar("class/hwmon/hwmon*/temp1_input", &g);
    long temp = 0;
    for (size_t i = 0; i < n; i++) {
        char driver[64];
        long long v;
        if (ler_vizinho(g.gl_pathv[i], "name", driver, sizeof driver) &&
            driver_gpu(driver) && ler_num(g.gl_pathv[i], &v)) {
            temp = v / 1000;
            break;
        }
    }
    globfree(&g);
    return temp;
}

static long ler_gpu_uso(void)
{
    glob_t g = {0};
    size_t n = listar("class/drm/card*/device/gpu_busy_percent", &g);
    long long v = 0;
    for (size_t i = 0; i < n; i++) {
        if (ler_num(g.gl_pathv[i], &v))
            break;
        v = 0;
    }
    globfree(&g);
    return v;
}

/* Primeira ventoinha ativa da placa-mãe (a da GPU não conta). */
static long ler_fan_rpm(void)
{
    glob_t g = {0};
    size_t n = listar("class/hwmon/hwmon*/fan*_input", &g);
    long rpm = 0;
    for (size_t i = 0; i < n && rpm == 0; i++) {
        char driver[64];
        long long v;
        if (ler_vizinho(g.gl_pathv[i], "name", driver, sizeof driver) &&
            !driver_gpu(driver) && ler_num(g.gl_pathv[i], &v))
            rpm = v;
    }
    globfree(&g);
    return rpm;
}

/* Uso desde a chamada anterior; a primeira devolve 0. */
static long ler_cpu_uso(void)
{
    static unsigned long long ocioso_ant, total_ant;
    unsigned long long c[8], ocioso, total = 0;
    char p[TAM_CAMINHO], buf[256];

    snprintf(p, sizeof p, "%s/stat", raiz_proc);
    /* user nice system idle iowait irq softirq steal */
    if (!ler(p, buf, sizeof buf) ||
        sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &c[0], &c[1],
               &c[2], &c[3], &c[4], &c[5], &c[6], &c[7]) != 8)
        return 0;
    ocioso = c[3] + c[4];
    for (int i = 0; i < 8; i++)
        total += c[i];

    long uso = 0;
    if (total_ant && total > total_ant) {
        double parado = (double)ocioso - (double)ocioso_ant;
        uso = (long)(100.0 * (1.0 - parado / (double)(total - total_ant)) + 0.5);
    }
    ocioso_ant = ocioso;
    total_ant = total;
    return uso;
}

static long ler_mem_uso(void)
{
    char p[TAM_CAMINHO], buf[4096];
    unsigned long long total, livre;
    snprintf(p, sizeof p, "%s/meminfo", raiz_proc);
    if (!ler(p, buf, sizeof buf))
        return 0;
    const char *t = strstr(buf, "MemTotal:"), *l = strstr(buf, "MemAvailable:");
    if (!t || !l || sscanf(t, "MemTotal: %llu", &total) != 1 ||
        sscanf(l, "MemAvailable: %llu", &livre) != 1 || total == 0)
        return 0;
    return (long)(100.0 * (1.0 - (double)livre / (double)total) + 0.5);
}

/* Potência via RAPL. O kernel só deixa o root ler; sem acesso, 0. */
static long ler_cpu_watts(void)
{
    static long long energia_ant = -1;
    static double instante_ant;
    char p[TAM_CAMINHO];
    long long energia;
    struct timespec ts;

    snprintf(p, sizeof p, "%s/class/powercap/intel-rapl:0/energy_uj", raiz_sys);
    if (!ler_num(p, &energia))
        return 0;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double agora = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
    long watts = 0;
    if (energia_ant >= 0 && energia >= energia_ant && agora > instante_ant)
        watts = (long)((double)(energia - energia_ant) / 1e6 / (agora - instante_ant) + 0.5);
    energia_ant = energia;
    instante_ant = agora;
    return watts;
}

static struct leitura ler_sensores(void)
{
    return (struct leitura){
        .cpu_temp = ler_cpu_temp(),
        .gpu_temp = ler_gpu_temp(),
        .cpu_uso = ler_cpu_uso(),
        .mem_uso = ler_mem_uso(),
        .gpu_uso = ler_gpu_uso(),
        .fan_rpm = ler_fan_rpm(),
        .cpu_watts = ler_cpu_watts(),
    };
}

/* ---------- visor ---------- */

static long limitar(long v, long max)
{
    return v < 0 ? 0 : v > max ? max : v;
}

static void montar_pacote(const struct leitura *l, uint8_t p[TAM_PACOTE])
{
    long fan = limitar(l->fan_rpm, 0xFFFF), watts = limitar(l->cpu_watts, 0xFFFF);
    p[0] = 0; /* report ID */
    p[1] = (uint8_t)limitar(l->cpu_temp, 255);
    p[2] = (uint8_t)limitar(l->gpu_temp, 255);
    p[3] = (uint8_t)limitar(l->cpu_uso, 255);
    p[4] = (uint8_t)limitar(l->mem_uso, 255);
    p[5] = (uint8_t)limitar(l->placa_temp, 255);
    p[6] = (uint8_t)limitar(l->gpu_uso, 255);
    p[7] = (uint8_t)(fan >> 8);
    p[8] = (uint8_t)(fan & 0xFF);
    p[9] = (uint8_t)(watts >> 8);
    p[10] = (uint8_t)(watts & 0xFF);
}

/* Acha o visor pelo ID USB, porque o número do hidraw pode mudar. */
static bool achar_visor(char *dev, size_t tam)
{
    glob_t g = {0};
    size_t n = listar("class/hidraw/hidraw*/device/uevent", &g);
    bool achou = false;
    for (size_t i = 0; i < n && !achou; i++) {
        char buf[1024];
        if (ler(g.gl_pathv[i], buf, sizeof buf) && strstr(buf, VISOR_ID)) {
            const char *nome = strstr(g.gl_pathv[i], "/hidraw/") + strlen("/hidraw/");
            snprintf(dev, tam, "/dev/%.*s", (int)strcspn(nome, "/"), nome);
            achou = true;
        }
    }
    globfree(&g);
    return achou;
}

#ifndef TESTE
static void dormir(double segundos)
{
    struct timespec ts = {.tv_sec = (time_t)segundos};
    ts.tv_nsec = (long)((segundos - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

/* Avisa uma vez por problema, para não encher o log enquanto espera. */
static void avisar(const char *msg)
{
    static char ultima[256];
    if (msg && strcmp(msg, ultima))
        fprintf(stderr, "Aguardando o visor: %s\n", msg);
    snprintf(ultima, sizeof ultima, "%s", msg ? msg : "");
}

/* Envia sem parar; se o visor sumir, espera ele voltar. */
static void rodar(double intervalo, bool detalhes, bool teste)
{
    const struct leitura fixa = {11, 22, 33, 44, 55, 66, 1777, 88};
    int fd = -1;

    ler_cpu_uso();
    for (;; ) {
        dormir(intervalo);
        if (fd < 0) {
            char dev[64];
            if (!achar_visor(dev, sizeof dev)) {
                avisar("não encontrado no USB");
                continue;
            }
            fd = open(dev, O_WRONLY | O_CLOEXEC);
            if (fd < 0) {
                avisar(strerror(errno));
                continue;
            }
            printf("Conectado ao visor em %s\n", dev);
        }

        struct leitura l = teste ? fixa : ler_sensores();
        uint8_t pacote[TAM_PACOTE];
        montar_pacote(&l, pacote);
        ssize_t n = write(fd, pacote, sizeof pacote);
        if (n != (ssize_t)sizeof pacote) {
            avisar(n < 0 ? strerror(errno) : "envio incompleto");
            close(fd);
            fd = -1;
            continue;
        }
        avisar(NULL);
        if (detalhes)
            printf("CPU %ld°C %ld%% %ldW | GPU %ld°C %ld%% | memória %ld%% | "
                   "placa %ld°C | ventoinha %ld RPM\n",
                   l.cpu_temp, l.cpu_uso, l.cpu_watts, l.gpu_temp, l.gpu_uso,
                   l.mem_uso, l.placa_temp, l.fan_rpm);
    }
}

static void ajuda(FILE *f)
{
    fputs("Uso: husky-freezy [opções]\n"
          "Envia os sensores do computador ao visor do water cooler Husky Freezy.\n\n"
          "  -i, --intervalo SEG  segundos entre envios, de 0.1 a 60 (padrão: 1)\n"
          "  -v, --detalhes       mostra cada leitura enviada\n"
          "  -t, --teste          envia números fixos, para identificar os campos\n"
          "  -h, --ajuda          mostra esta ajuda\n", f);
}

int main(int argc, char **argv)
{
    static const struct option opcoes[] = {
        {"intervalo", required_argument, NULL, 'i'},
        {"detalhes", no_argument, NULL, 'v'},
        {"teste", no_argument, NULL, 't'},
        {"ajuda", no_argument, NULL, 'h'},
        {0},
    };
    double intervalo = 1.0;
    bool detalhes = false, teste = false;
    char *fim;
    int o;

    setvbuf(stdout, NULL, _IOLBF, 0);
    while ((o = getopt_long(argc, argv, "i:vth", opcoes, NULL)) != -1) {
        switch (o) {
        case 'i':
            intervalo = strtod(optarg, &fim);
            if (fim == optarg || *fim || !(intervalo >= 0.1 && intervalo <= 60)) {
                fputs("O intervalo deve ser de 0.1 a 60 segundos.\n", stderr);
                return 2;
            }
            break;
        case 'v': detalhes = true; break;
        case 't': teste = true; break;
        case 'h': ajuda(stdout); return 0;
        default: ajuda(stderr); return 2;
        }
    }
    if (optind < argc) {
        ajuda(stderr);
        return 2;
    }
    rodar(intervalo, detalhes, teste);
}
#endif

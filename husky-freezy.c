/*
 * husky-freezy: envia os sensores do computador ao visor do water cooler
 * Husky Freezy (HCF300 / HKCF300).
 *
 * Como funciona, uma vez por segundo:
 *
 *     /sys e /proc  -->  struct leitura  -->  11 bytes  -->  /dev/hidrawN
 *      (sensores)       (ler_sensores)    (montar_pacote)      (visor)
 *
 * No Linux, sensores e dispositivos aparecem como arquivos. Por isso o programa
 * inteiro se resume a abrir, ler e escrever arquivos.
 *
 * Sugestão de leitura: comece pelo fim, em main() e rodar(), e suba conforme
 * as funções forem aparecendo. O guia de estudo está em docs/CODIGO.md.
 */

/* Libera funções além do C padrão, como getopt_long(). Precisa vir antes dos
 * #include, porque são eles que consultam esta definição. */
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

/* Linha que o kernel escreve no "uevent" do visor.
 * 0003 = barramento USB, AA88 = fabricante (VID), 8666 = produto (PID). */
#define VISOR_ID "HID_ID=0003:0000AA88:00008666"
#define TAM_PACOTE 11   /* report ID 0 + 10 bytes de dados */
#define TAM_CAMINHO 512 /* tamanho máximo dos caminhos que montamos */

/* Onde procurar os sensores. São variáveis, e não constantes, para que os
 * testes apontem para uma pasta com arquivos falsos (veja teste.c). */
static const char *raiz_sys = "/sys";
static const char *raiz_proc = "/proc";

/* Uma leitura completa dos sensores: temperaturas em °C, usos em %. */
struct leitura {
    long cpu_temp, gpu_temp, cpu_uso, mem_uso, placa_temp, gpu_uso, fan_rpm, cpu_watts;
};

/* ---------- leitura de arquivos ---------- */

/*
 * Lê um arquivo pequeno como texto e tira a quebra de linha do final.
 * Devolve false se o arquivo não existir ou não puder ser lido.
 *
 * "tam" é o tamanho total de buf. Lemos no máximo tam - 1 bytes para sobrar
 * espaço para o '\0', que marca o fim de toda string em C.
 *
 * O_CLOEXEC fecha o arquivo se o processo executar outro programa. Aqui isso
 * não acontece, mas é um bom hábito.
 */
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

/*
 * Lê um arquivo que contém só um número inteiro.
 *
 * strtoll() deixa "fim" apontando para o primeiro caractere que não converteu:
 *   fim == buf     nenhum dígito foi lido (arquivo vazio ou com letras)
 *   *fim != '\0'   sobrou texto depois do número
 *   errno != 0     o número não cabe em um long long
 * atoi() seria mais curta, mas devolveria 0 nesses erros, sem avisar.
 */
static bool ler_num(const char *caminho, long long *valor)
{
    char buf[64], *fim;
    if (!ler(caminho, buf, sizeof buf))
        return false;
    errno = 0;
    *valor = strtoll(buf, &fim, 10);
    return errno == 0 && fim != buf && *fim == '\0';
}

/*
 * Lista os arquivos de /sys que batem com o padrão, em ordem alfabética, e
 * devolve quantos achou. glob() entende o "*" do mesmo jeito que o terminal.
 *
 * glob() reserva memória para a lista: quem chama listar() precisa chamar
 * globfree() depois, mesmo que o resultado seja 0.
 */
static size_t listar(const char *padrao, glob_t *g)
{
    char p[TAM_CAMINHO];
    snprintf(p, sizeof p, "%s/%s", raiz_sys, padrao);
    return glob(p, 0, NULL, g) == 0 ? g->gl_pathc : 0;
}

/*
 * Lê um arquivo que fica na mesma pasta de outro. Por exemplo, a partir de
 * ".../hwmon2/temp1_label" e "name", lê ".../hwmon2/name".
 *
 * "%.*s" imprime só os primeiros N caracteres de uma string. Aqui, N é a
 * distância até a última barra, ou seja, o tamanho do nome da pasta.
 */
static bool ler_vizinho(const char *caminho, const char *nome, char *buf, size_t tam)
{
    char p[TAM_CAMINHO];
    const char *barra = strrchr(caminho, '/');
    snprintf(p, sizeof p, "%.*s/%s", (int)(barra - caminho), caminho, nome);
    return ler(p, buf, tam);
}

/* Diz se o driver é de placa de vídeo. strcmp() devolve 0 quando as strings são
 * iguais, por isso o "!" na frente. */
static bool driver_gpu(const char *nome)
{
    return !strcmp(nome, "amdgpu") || !strcmp(nome, "nouveau") ||
           !strcmp(nome, "xe") || !strcmp(nome, "i915");
}

/* ---------- sensores: devolvem 0 quando a leitura não existe ---------- */

/*
 * Em /sys/class/hwmon há uma pasta para cada chip de sensores:
 *
 *   hwmon2/name          "coretemp"       nome do driver
 *   hwmon2/temp1_label   "Package id 0"   o que o sensor mede
 *   hwmon2/temp1_input   "43000"          valor em milésimos de °C
 *
 * O número da pasta pode mudar a cada boot, então procuramos pelo nome.
 */

/*
 * Temperatura do processador inteiro, e não de um núcleo só.
 *
 * A tabela vai do sensor preferido ao menos preferido: coretemp é o driver da
 * Intel; k10temp e zenpower são da AMD.
 *
 * "static" dentro da função faz a tabela existir uma vez só, em vez de ser
 * recriada a cada chamada.
 */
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
            /* troca o final do nome: temp1_label -> temp1_input */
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

/* Temperatura da primeira placa de vídeo encontrada. */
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

/* Uso da GPU em %. O driver amdgpu já entrega o valor pronto neste arquivo. */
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

/*
 * Uso da CPU em %, desde a chamada anterior. A primeira chamada devolve 0.
 *
 * /proc/stat não informa o uso, e sim quanto tempo a CPU passou em cada estado
 * desde que o computador ligou. Para saber o uso, comparamos duas leituras:
 *
 *     uso = 1 - (tempo parado no período / tempo total no período)
 *
 * As variáveis "static" guardam a leitura anterior entre uma chamada e outra.
 * Somar 0.5 antes de converter para long arredonda, em vez de cortar.
 */
static long ler_cpu_uso(void)
{
    static unsigned long long ocioso_ant, total_ant;
    unsigned long long c[8], ocioso, total = 0;
    char p[TAM_CAMINHO], buf[256];

    snprintf(p, sizeof p, "%s/stat", raiz_proc);
    /* ordem das colunas: user nice system idle iowait irq softirq steal */
    if (!ler(p, buf, sizeof buf) ||
        sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &c[0], &c[1],
               &c[2], &c[3], &c[4], &c[5], &c[6], &c[7]) != 8)
        return 0;
    ocioso = c[3] + c[4]; /* idle + iowait */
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

/*
 * Uso da memória em %. Usamos MemAvailable, e não MemFree: o Linux ocupa a
 * memória livre com cache, que ele devolve assim que algum programa precisa.
 */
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

/*
 * Potência da CPU em watts, pelo medidor de energia do processador (RAPL).
 *
 * O arquivo traz a energia gasta até agora, em microjoules. Como watt é joule
 * por segundo, dividimos a energia gasta entre duas leituras pelo tempo que
 * passou. O contador volta a zero de tempos em tempos; nessa hora a leitura
 * nova é menor que a anterior, e devolvemos 0 só naquela vez.
 *
 * O kernel só deixa o root ler este arquivo. Rodando como usuário comum, o
 * resultado é sempre 0.
 *
 * CLOCK_MONOTONIC é um relógio que nunca anda para trás, mesmo se a hora do
 * computador for ajustada.
 */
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

/* Junta todas as leituras. Os campos que não aparecem aqui, como placa_temp,
 * ficam em 0: em C, é o que acontece com o resto de uma struct inicializada. */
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

/* Mantém v entre 0 e max. Sem isso, 256 viraria 0 ao ser guardado em um byte. */
static long limitar(long v, long max)
{
    return v < 0 ? 0 : v > max ? max : v;
}

/*
 * Converte a leitura no formato que o visor entende (veja docs/PROTOCOLO.md).
 *
 * Ventoinha e potência podem passar de 255, então ocupam dois bytes cada, com
 * o mais significativo primeiro (big-endian). Exemplo com 1777 RPM:
 *
 *     1777 = 0x06F1   ->   1777 >> 8 = 0x06   e   1777 & 0xFF = 0xF1
 */
static void montar_pacote(const struct leitura *l, uint8_t p[TAM_PACOTE])
{
    long fan = limitar(l->fan_rpm, 0xFFFF), watts = limitar(l->cpu_watts, 0xFFFF);
    p[0] = 0; /* report ID: o visor não usa, mas o Linux exige este byte */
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

/*
 * Acha o visor pelo ID USB e escreve em "dev" o caminho dele, como
 * "/dev/hidraw3". Teclados e mouses também aparecem como hidraw, e o número
 * pode mudar a cada boot, por isso não dá para deixar o caminho fixo.
 */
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

/* Daqui para baixo é o programa em si. teste.c define TESTE antes de incluir
 * este arquivo, para usar as funções acima com o main() dele. */
#ifndef TESTE
/* Pausa por um número de segundos que pode ter casas decimais. nanosleep() quer
 * a parte inteira e a fração (em nanossegundos) separadas. */
static void dormir(double segundos)
{
    struct timespec ts = {.tv_sec = (time_t)segundos};
    ts.tv_nsec = (long)((segundos - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
}

/*
 * Mostra um problema uma vez só, para não encher o log enquanto esperamos o
 * visor voltar. avisar(NULL) indica que está tudo bem de novo.
 */
static void avisar(const char *msg)
{
    static char ultima[256];
    if (msg && strcmp(msg, ultima))
        fprintf(stderr, "Aguardando o visor: %s\n", msg);
    snprintf(ultima, sizeof ultima, "%s", msg ? msg : "");
}

/*
 * Laço principal: lê os sensores, monta o pacote e envia, sem parar.
 *
 * "fd" (file descriptor) é o número que representa o visor aberto; -1 quer
 * dizer desconectado. Se o envio falhar, por exemplo porque o cabo foi
 * retirado, fechamos o visor e a próxima volta tenta achá-lo de novo.
 */
static void rodar(double intervalo, bool detalhes, bool teste)
{
    const struct leitura fixa = {11, 22, 33, 44, 55, 66, 1777, 88};
    int fd = -1;

    ler_cpu_uso(); /* primeira leitura, só para ter com o que comparar */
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

/* Texto de ajuda: vai para stdout quando foi pedido, e para stderr em erros. */
static void ajuda(FILE *f)
{
    fputs("Uso: husky-freezy [opções]\n"
          "Envia os sensores do computador ao visor do water cooler Husky Freezy.\n\n"
          "  -i, --intervalo SEG  segundos entre envios, de 0.1 a 60 (padrão: 1)\n"
          "  -v, --detalhes       mostra cada leitura enviada\n"
          "  -t, --teste          envia números fixos, para identificar os campos\n"
          "  -h, --ajuda          mostra esta ajuda\n", f);
}

/*
 * Lê as opções do terminal e começa o laço principal.
 * Código de saída: 0 = tudo certo, 2 = opção inválida.
 */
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

    /* Escreve a cada linha. Sem isso, as mensagens demorariam a aparecer no
     * journal, porque a saída só é descarregada quando o buffer enche. */
    setvbuf(stdout, NULL, _IOLBF, 0);

    /* Em "i:vth", os dois-pontos indicam que -i recebe um valor. */
    while ((o = getopt_long(argc, argv, "i:vth", opcoes, NULL)) != -1) {
        switch (o) {
        case 'i':
            intervalo = strtod(optarg, &fim);
            /* escrito com "!" para recusar também "nan", que falha em toda
             * comparação */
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
    rodar(intervalo, detalhes, teste); /* só termina com um sinal, como Ctrl+C */
}
#endif

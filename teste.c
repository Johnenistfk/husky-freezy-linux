/* Testes: usam uma árvore /sys e /proc falsa, sem tocar no visor. */
#define TESTE
#include "husky-freezy.c"
#include <sys/stat.h>

static char raiz[] = "/tmp/husky-teste-XXXXXX";
static int falhas, total;

#define CONFERE(cond) do { total++; if (!(cond)) { falhas++; \
    fprintf(stderr, "FALHOU linha %d: %s\n", __LINE__, #cond); } } while (0)

static void criar(const char *nome, const char *texto)
{
    char p[TAM_CAMINHO];
    snprintf(p, sizeof p, "%s/%s", raiz, nome);
    for (char *b = p + strlen(raiz) + 1; (b = strchr(b, '/')); b++) {
        *b = '\0';
        mkdir(p, 0700);
        *b = '/';
    }
    FILE *f = fopen(p, "w");
    if (!f) { perror(p); exit(1); }
    fputs(texto, f);
    fclose(f);
}

int main(void)
{
    char dev[64];
    uint8_t p[TAM_PACOTE];
    if (!mkdtemp(raiz)) { perror("mkdtemp"); return 1; }
    raiz_sys = raiz_proc = raiz;

    /* ordem dos campos e limites */
    montar_pacote(&(struct leitura){11, 22, 33, 44, 55, 66, 1777, 300}, p);
    CONFERE(!memcmp(p, (uint8_t[]){0, 11, 22, 33, 44, 55, 66, 6, 241, 1, 44}, TAM_PACOTE));
    montar_pacote(&(struct leitura){.cpu_temp = 999, .gpu_temp = -5, .fan_rpm = 1000000}, p);
    CONFERE(!memcmp(p, (uint8_t[]){0, 255, 0, 0, 0, 0, 0, 255, 255, 0, 0}, TAM_PACOTE));

    /* sem sensores, tudo é zero */
    struct leitura l = ler_sensores();
    CONFERE(!memcmp(&l, &(struct leitura){0}, sizeof l));
    CONFERE(!achar_visor(dev, sizeof dev));

    /* temperaturas; a ventoinha da GPU não conta */
    criar("class/hwmon/hwmon0/name", "amdgpu\n");
    criar("class/hwmon/hwmon0/temp1_input", "49000\n");
    criar("class/hwmon/hwmon0/fan1_input", "1500\n");
    criar("class/hwmon/hwmon1/name", "coretemp\n");
    criar("class/hwmon/hwmon1/temp1_label", "Package id 0\n");
    criar("class/hwmon/hwmon1/temp1_input", "43900\n");
    criar("class/hwmon/hwmon1/temp2_label", "Core 0\n");
    criar("class/hwmon/hwmon1/temp2_input", "99000\n");
    CONFERE(ler_cpu_temp() == 43);
    CONFERE(ler_gpu_temp() == 49);
    CONFERE(ler_fan_rpm() == 0);
    criar("class/hwmon/hwmon2/name", "nct6779\n");
    criar("class/hwmon/hwmon2/fan1_input", "0\n");
    criar("class/hwmon/hwmon2/fan2_input", "1200\n");
    CONFERE(ler_fan_rpm() == 1200);

    criar("class/drm/card1/device/gpu_busy_percent", "37\n");
    CONFERE(ler_gpu_uso() == 37);

    criar("stat", "cpu  100 0 0 100 0 0 0 0 0 0\ncpu0 1 2 3\n");
    CONFERE(ler_cpu_uso() == 0);
    criar("stat", "cpu  125 0 0 175 0 0 0 0 0 0\ncpu0 1 2 3\n");
    CONFERE(ler_cpu_uso() == 25);

    criar("meminfo", "MemTotal: 1000 kB\nMemFree: 1 kB\nMemAvailable: 600 kB\n");
    CONFERE(ler_mem_uso() == 40);

    /* texto inválido não vira número */
    criar("class/drm/card1/device/gpu_busy_percent", "lixo\n");
    CONFERE(ler_gpu_uso() == 0);

    criar("class/hidraw/hidraw0/device/uevent", "HID_ID=0003:0000258A:00000016\n");
    CONFERE(!achar_visor(dev, sizeof dev));
    criar("class/hidraw/hidraw7/device/uevent", "DRIVER=x\n" VISOR_ID "\nHID_NAME=y\n");
    CONFERE(achar_visor(dev, sizeof dev) && !strcmp(dev, "/dev/hidraw7"));

    printf("%d de %d verificações passaram\n", total - falhas, total);
    return falhas != 0;
}

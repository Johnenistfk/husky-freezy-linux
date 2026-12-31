# Como o visor se comunica

## O dispositivo

O visor é um dispositivo **USB HID**, a mesma categoria de teclados e mouses. Por
isso o Linux já o reconhece, sem precisar de um driver próprio.

| | |
|---|---|
| Fabricante (VID) | `AA88` |
| Produto (PID) | `8666` |
| Nome informado | `铭研科技 温度显示HID设备` ("dispositivo HID de exibição de temperatura") |

No Linux ele aparece como `/dev/hidrawN`, onde `N` pode mudar a cada boot.

## O pacote

O computador envia 11 bytes por vez. O programa oficial faz isso uma vez por
segundo, por padrão. Não foi encontrado nele nenhum comando de inicialização.

| Byte | Conteúdo | Unidade |
|---|---|---|
| 0 | Report ID, sempre `0` | |
| 1 | Temperatura da CPU | °C |
| 2 | Temperatura da GPU | °C |
| 3 | Uso da CPU | % |
| 4 | Uso da memória | % |
| 5 | Temperatura da placa-mãe | °C |
| 6 | Uso da GPU | % |
| 7 e 8 | Rotação da ventoinha | RPM |
| 9 e 10 | Potência da CPU | W |

O **report ID** serve para dispositivos com vários tipos de mensagem. Este só tem
um, então o byte é `0`. O Linux o retira antes de enviar, e o visor recebe os 10
bytes restantes.

Rotação e potência usam **dois bytes**, porque um byte só vai até 255. O mais
significativo vem primeiro (*big-endian*).

### Exemplo

CPU a 43 °C com 5% de uso, GPU a 48 °C, memória em 42% e ventoinha a 1777 RPM:

```
00  2B  30  05  2A  00  00  06 F1  00 00
│   │   │   │   │   │   │   └─┬─┘  └─┬─┘
│   │   │   │   │   │   │     │      └─ potência: 0 W
│   │   │   │   │   │   │     └─ ventoinha: 0x06F1 = 1777 RPM
│   │   │   │   │   │   └─ uso da GPU: 0%
│   │   │   │   │   └─ placa-mãe: 0 °C
│   │   │   │   └─ memória: 0x2A = 42%
│   │   │   └─ uso da CPU: 5%
│   │   └─ GPU: 0x30 = 48 °C
│   └─ CPU: 0x2B = 43 °C
└─ report ID
```

### O que foi confirmado

A ordem dos campos vem do código do programa oficial. No visor, só a temperatura
da CPU foi confirmada: ao enviar `11`, ele mostrou 11.

## Como foi descoberto

1. **O dispositivo.** Os arquivos `/sys/class/hidraw/*/device/uevent` mostram o
   nome e o ID de cada dispositivo HID. O do visor já dizia para que ele servia.
2. **O tamanho da mensagem.** O arquivo `report_descriptor`, na mesma pasta,
   descreve o que o dispositivo aceita: 10 campos de 8 bits.
3. **O instalador.** O programa oficial (V3.0) usa Inno Setup, que o
   `innoextract` abre sem executar nada.
4. **O código.** Os executáveis são .NET, que pode ser convertido de volta em C#
   legível com o ILSpy. A busca pelo ID do visor levou à função que monta o pacote.
5. **O teste.** Enviar um número diferente para cada campo mostra o que o visor
   exibe. É o que faz a opção `--teste`.

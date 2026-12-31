# Como o código funciona

Guia para estudar o [`husky-freezy.c`](../husky-freezy.c). Os comentários do código
explicam cada função; aqui está a visão geral.

## A ideia central

No Linux, quase tudo aparece como arquivo:

| Arquivo | O que é |
|---|---|
| `/sys/class/hwmon/hwmon2/temp1_input` | Temperatura da CPU |
| `/proc/stat` | Tempo de uso da CPU |
| `/proc/meminfo` | Memória |
| `/dev/hidraw3` | O visor |

Os números em `hwmon2` e `hidraw3` variam de um computador para outro. Você pode
ver os valores pelo terminal, sem programar nada:

```bash
cat /sys/class/hwmon/*/name
cat /sys/class/hwmon/*/temp1_input    # em milésimos: 43000 = 43 °C
```

## O caminho dos dados

```
main()                   lê as opções do terminal
 └─ rodar()              repete a cada segundo:
     ├─ achar_visor()    1. encontra o visor, se ainda não estiver aberto
     ├─ ler_sensores()   2. preenche uma struct leitura
     ├─ montar_pacote()  3. converte a struct em 11 bytes
     └─ write()          4. envia os bytes ao visor
```

## Ordem sugerida de leitura

1. **`main()` e `rodar()`**, no fim do arquivo: mostram o programa inteiro.
2. **`struct leitura` e `montar_pacote()`**: como números viram bytes. Leia junto
   com o [protocolo](PROTOCOLO.md).
3. **`ler()` e `ler_num()`**: a base de todas as leituras.
4. **`ler_mem_uso()`**: um dos sensores mais simples.
5. **`ler_cpu_uso()`**: precisa lembrar da leitura anterior.
6. **`ler_cpu_temp()`**: o mais completo, com busca entre vários sensores.
7. **`teste.c`**: como testar isso sem ter o hardware.

## Conceitos de C que aparecem

| Conceito | Onde ver |
|---|---|
| Abrir, ler e fechar arquivos | `ler()` |
| Strings e o `'\0'` final | `ler()` |
| Tratamento de erros com `errno` | `ler_num()`, `rodar()` |
| Devolver um valor por ponteiro | `ler_num()` |
| Liberar memória reservada | `listar()` e `globfree()` |
| Operações com bits (`>>`, `&`) | `montar_pacote()` |
| Variáveis `static` dentro de funções | `ler_cpu_uso()` |
| Structs | `struct leitura`, `ler_sensores()` |
| Opções de linha de comando | `main()` |

## Algumas decisões

- **Sensor ausente vale 0.** Falta de um sensor não deve derrubar o programa.
- **Busca por nome, não por número.** `hwmon2` e `hidraw3` podem mudar a cada boot.
- **Reconexão no próprio laço.** Se o visor sumir, o programa espera em vez de
  terminar.
- **Sem root.** A regra udev libera só este dispositivo.

## Testes

```bash
make check
```

Os testes criam uma pasta temporária que imita `/sys` e `/proc`, com valores
conhecidos, e conferem o resultado. Assim funcionam em qualquer computador, mesmo
sem o visor.

O `teste.c` inclui o `husky-freezy.c` inteiro com `#include`. Não é comum, mas
permite testar as funções `static`, que não são visíveis fora do arquivo delas.

Eles são compilados com o **AddressSanitizer** e o **UBSan**, que interrompem o
programa ao encontrar erros de memória e comportamento indefinido, comuns em C. No
Fedora, instale antes `libasan` e `libubsan`.

## Exercícios

Do mais fácil ao mais difícil:

1. Mude os números do `--teste` e veja o resultado no visor.
2. Crie uma opção `--fahrenheit`. A fórmula é `F = C * 9 / 5 + 32`.
3. Crie uma opção que mostre a temperatura da GPU no lugar da CPU.
4. Suavize a temperatura com a média das últimas 5 leituras.
5. Preencha `placa_temp` com o sensor da placa-mãe, se o seu computador tiver um.

Pare o serviço antes de testar (`systemctl --user stop husky-freezy`), para que os
dois não escrevam no visor ao mesmo tempo. Escreva também um teste em `teste.c` para
cada mudança.

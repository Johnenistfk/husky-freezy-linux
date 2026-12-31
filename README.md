# husky-freezy-linux

Mostra a temperatura da CPU no visor do water cooler **Husky Freezy**
(HCF300 / HKCF300) no Linux. O programa oficial só funciona no Windows.

- Escrito em C, sem dependências além da libc
- Roda em segundo plano, sem root, usando cerca de 2 MB de memória
- Inicia junto com a sua sessão

**Quer entender ou estudar o projeto?** Veja [como o código funciona](docs/CODIGO.md)
e [como o visor se comunica](docs/PROTOCOLO.md).

## Compatibilidade

Testado em um computador com Omarchy (Arch Linux), processador Intel e placa de
vídeo AMD. Deve funcionar em outras distribuições com systemd e em processadores
AMD, mas isso ainda não foi testado.

Para saber se o seu visor é o mesmo, rode:

```bash
grep -l "AA88:00008666" /sys/class/hidraw/*/device/uevent
```

Se aparecer um caminho, como `/sys/class/hidraw/hidraw3/device/uevent`, ele é
compatível. Se não aparecer nada, confira o cabo USB do water cooler.

## Instalação

### 1. Instale as ferramentas

| Distribuição | Comando |
|---|---|
| Arch, Omarchy, Manjaro | `sudo pacman -S --needed base-devel git` |
| Debian, Ubuntu, Mint | `sudo apt install build-essential git` |
| Fedora | `sudo dnf install gcc make git` |

### 2. Baixe o projeto

```bash
git clone https://github.com/Johnenistfk/husky-freezy-linux.git
cd husky-freezy-linux
```

### 3. Libere o acesso ao visor

Por padrão, só o root pode escrever no visor. Esta regra dá acesso ao usuário
que está usando o computador:

```bash
sudo install -m644 70-husky-freezy.rules /etc/udev/rules.d/
sudo udevadm control --reload
sudo udevadm trigger --action=change --subsystem-match=hidraw
```

### 4. Compile e instale

Sem `sudo`, porque a instalação é só para o seu usuário:

```bash
make install
```

Pronto: o visor já deve mostrar a temperatura, e o programa vai iniciar sozinho
nas próximas vezes.

## Uso

```bash
systemctl --user status husky-freezy     # ver se está rodando
systemctl --user restart husky-freezy    # reiniciar
systemctl --user stop husky-freezy       # parar
journalctl --user -u husky-freezy        # ver as mensagens
```

Para rodar à mão, pare o serviço antes e use o executável da pasta do projeto:

```bash
./husky-freezy --detalhes       # mostra cada leitura enviada
./husky-freezy --teste          # envia números fixos: a CPU deve marcar 11
./husky-freezy --intervalo 2    # envia a cada 2 segundos
./husky-freezy --ajuda          # lista as opções
```

Use `Ctrl+C` para sair e `systemctl --user start husky-freezy` para voltar ao
normal.

## Problemas comuns

As mensagens aparecem em `journalctl --user -u husky-freezy`.

| Sintoma | O que fazer |
|---|---|
| `Aguardando o visor: não encontrado no USB` | Confira o cabo USB e o comando da seção [Compatibilidade](#compatibilidade). |
| `Aguardando o visor: Permission denied` | Refaça o passo 3. Se continuar, reinicie o computador. |
| O visor mostra 0 | O sensor da CPU não foi encontrado. Rode `cat /sys/class/hwmon/*/name`: deve aparecer `coretemp` (Intel), `k10temp` ou `zenpower` (AMD). |
| O visor mostra sempre 11 | O modo `--teste` ficou aberto. Feche-o e reinicie o serviço. |

## Atualizar

```bash
git pull
make install
```

## Desinstalar

```bash
make uninstall
sudo rm /etc/udev/rules.d/70-husky-freezy.rules
```

## Limitações

O protocolo prevê mais dados do que a temperatura da CPU, mas alguns são
enviados como 0:

- **Temperatura da placa-mãe:** ainda não é lida.
- **Potência da CPU:** o Linux só deixa o root ler esse valor.
- **Ventoinha:** depende de haver driver para os sensores da placa-mãe.
- **Uso da GPU:** só é lido em placas cujo driver informa esse dado, como o `amdgpu`.

No visor usado nos testes, só a temperatura da CPU foi vista.

## Arquivos

| Arquivo | Para que serve |
|---|---|
| `husky-freezy.c` | O programa |
| `teste.c` | Testes automáticos (`make check`) |
| `Makefile` | Comandos para compilar, testar e instalar |
| `husky-freezy.service` | Faz o programa rodar em segundo plano |
| `70-husky-freezy.rules` | Libera o acesso ao visor |
| `docs/` | Explicações do código e do protocolo |

## Aviso

Projeto independente, sem ligação com a Husky. O protocolo foi descoberto por
engenharia reversa, para permitir o uso do visor no Linux. Nenhum arquivo do
programa original faz parte deste repositório. Use por sua conta e risco.

## Licença

[MIT](LICENSE): você pode usar, modificar e distribuir, desde que mantenha o aviso
de direitos autorais.

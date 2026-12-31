# husky-freezy-linux

Mostra a temperatura da CPU no visor do water cooler **Husky Freezy**
(HCF300 / HKCF300) no Linux. O programa oficial só funciona no Windows.

Escrito em C, sem dependências além da libc.

## Instalar

Precisa de `gcc`, `make` e systemd.

```bash
# Permite acessar o visor sem root (só na primeira vez)
sudo install -m644 70-husky-freezy.rules /etc/udev/rules.d/
sudo udevadm control --reload
sudo udevadm trigger --action=change --subsystem-match=hidraw

# Compila, instala e inicia junto com a sessão
make install
```

Para remover: `make uninstall` e apague `/etc/udev/rules.d/70-husky-freezy.rules`.

## Usar

```bash
systemctl --user status husky-freezy     # está rodando?
systemctl --user restart husky-freezy    # reiniciar
journalctl --user -u husky-freezy        # mensagens
```

Para testar à mão, pare o serviço antes (`systemctl --user stop husky-freezy`):

```bash
./husky-freezy --detalhes   # mostra cada leitura enviada
./husky-freezy --teste      # números fixos: a CPU deve marcar 11
```

`make check` roda os testes, sem tocar no visor.

## Protocolo

Dispositivo USB HID `AA88:8666`. O computador envia um pacote por segundo:
o report ID `0`, seguido de 10 bytes.

| Byte | Conteúdo |
|------|----------|
| 1 | Temperatura da CPU (°C) |
| 2 | Temperatura da GPU (°C) |
| 3 | Uso da CPU (%) |
| 4 | Uso da memória (%) |
| 5 | Temperatura da placa-mãe (°C) |
| 6 | Uso da GPU (%) |
| 7–8 | Rotação da ventoinha (RPM, big-endian) |
| 9–10 | Potência da CPU (W, big-endian) |

A ordem dos campos vem da análise do programa oficial (V3.0). No visor, só a
temperatura da CPU foi confirmada.

## Limitações

- A temperatura da placa-mãe não é lida: vai sempre como 0.
- A potência da CPU vai como 0, porque o kernel só deixa o root lê-la.
- A ventoinha depende de o Linux ter driver para os sensores da placa-mãe.
- Temperatura e uso da GPU foram testados só com AMD.

Projeto independente, sem ligação com a Husky.

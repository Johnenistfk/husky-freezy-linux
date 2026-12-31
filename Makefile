# make             compila o programa
# make check       roda os testes (não usa o visor)
# make install     instala para o usuário atual e inicia o serviço
# make uninstall   desfaz o make install
# make clean       apaga os arquivos compilados

# -Wall e -Wextra ligam os avisos do compilador, que apontam erros comuns.
CFLAGS ?= -O2
CFLAGS += -std=c17 -Wall -Wextra

husky-freezy: husky-freezy.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

# -fsanitize encontra erros de memória e comportamento indefinido nos testes.
teste: teste.c husky-freezy.c
	$(CC) -std=c17 -Wall -Wextra -g -fsanitize=address,undefined -o $@ $<

check: teste
	@./teste; r=$$?; rm -rf /tmp/husky-teste-??????; exit $$r

install: husky-freezy
	install -Dm755 husky-freezy $(HOME)/.local/bin/husky-freezy
	install -Dm644 husky-freezy.service $(HOME)/.config/systemd/user/husky-freezy.service
	systemctl --user daemon-reload
	systemctl --user enable husky-freezy.service
	systemctl --user restart husky-freezy.service

uninstall:
	-systemctl --user disable --now husky-freezy.service
	rm -f $(HOME)/.local/bin/husky-freezy $(HOME)/.config/systemd/user/husky-freezy.service
	systemctl --user daemon-reload

clean:
	rm -f husky-freezy teste

.PHONY: check install uninstall clean

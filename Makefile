CFLAGS ?= -O2
CFLAGS += -std=c17 -Wall -Wextra

husky-freezy: husky-freezy.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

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

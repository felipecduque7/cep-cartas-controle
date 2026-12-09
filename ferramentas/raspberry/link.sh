#!/usr/bin/env bash
# Mostra o link público atual do painel (muda cada vez que o túnel reinicia).
procurar() { "$@" journalctl -u cep-tunel.service --no-pager -o cat 2>/dev/null |
             grep -o 'https://[a-z0-9-]*\.trycloudflare\.com' | grep -v '//api\.' | tail -n 1; }
LINK="$(procurar)"
[ -z "$LINK" ] && LINK="$(procurar sudo)"     # sem permissão para ler o log, tenta com sudo
if [ -z "$LINK" ]; then
  echo "Nenhum link ainda. Confira se o Pi tem internet e veja: sudo journalctl -u cep-tunel -n 30" >&2
  exit 1
fi
echo "  $LINK"

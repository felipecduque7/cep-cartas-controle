#!/data/data/com.termux/files/usr/bin/bash
# Projeto I: publica na internet o site que roda no próprio Cardputer (servidor embarcado).
# O Cardputer mostra o IP dele na tela. No Termux do celular que faz o roteador:
#   bash ferramentas/android/tunel.sh 192.168.43.77
# Ctrl+C fecha o túnel.
IP="$1"
if [ -z "$IP" ]; then
  echo "Uso: bash ferramentas/android/tunel.sh IP_DO_CARDPUTER   (o IP aparece na tela do Cardputer)"
  exit 1
fi
PASTA="$(cd "$(dirname "$0")/../.." && pwd)"
LOG="$PASTA/saida_malha/tunel_cardputer.log"
mkdir -p "$PASTA/saida_malha"

if ! curl -s -m 5 -o /dev/null "http://$IP/dados"; then
  echo "O Cardputer não respondeu em http://$IP/dados."
  echo "Confira se ele está no roteador deste celular e se o IP está certo."
  exit 1
fi

termux-wake-lock 2>/dev/null || true
cloudflared tunnel --no-autoupdate --url "http://$IP" > "$LOG" 2>&1 &
TUNEL=$!
trap 'kill $TUNEL 2>/dev/null; termux-wake-unlock 2>/dev/null' EXIT

echo "Abrindo o túnel para o Cardputer em http://$IP ..."
for _ in $(seq 1 30); do
  LINK="$(grep -o 'https://[a-z0-9-]*\.trycloudflare\.com' "$LOG" | grep -v '//api\.' | tail -n 1)"
  [ -n "$LINK" ] && break
  sleep 1
done
if [ -z "$LINK" ]; then
  echo "O túnel não respondeu em 30 s (o celular tem internet?). Veja $LOG"
  exit 1
fi
echo
echo "======================================================================"
echo "  LINK PARA O PROFESSOR:  $LINK"
echo "  (o site roda no Cardputer; o celular só repassa os acessos)"
echo "======================================================================"
echo "Ctrl+C fecha o túnel."
wait $TUNEL

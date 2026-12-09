#!/data/data/com.termux/files/usr/bin/bash
# Inicia o CEP remoto no celular (Termux): o túnel de acesso remoto e o servidor do CEP.
#   bash ferramentas/android/iniciar.sh            (modo ruido, código 2026)
#   bash ferramentas/android/iniciar.sh 4321       (outro código para as ações no site)
# Ctrl+C encerra o servidor, gera o relatório PDF e fecha o túnel.
CODIGO="${1:-2026}"
PASTA="$(cd "$(dirname "$0")/../.." && pwd)"
LOG="$PASTA/saida_malha/tunel.log"
mkdir -p "$PASTA/saida_malha"
cd "$PASTA" || exit 1

termux-wake-lock 2>/dev/null || true    # o Android não suspende o Termux com a tela apagada

cloudflared tunnel --no-autoupdate --url http://localhost:8000 > "$LOG" 2>&1 &
TUNEL=$!
trap 'kill $TUNEL 2>/dev/null; termux-wake-unlock 2>/dev/null' EXIT

echo "Abrindo o túnel de acesso remoto..."
for _ in $(seq 1 30); do
  LINK="$(grep -o 'https://[a-z0-9-]*\.trycloudflare\.com' "$LOG" | grep -v '//api\.' | tail -n 1)"
  [ -n "$LINK" ] && break
  sleep 1
done
echo
if [ -n "$LINK" ]; then
  echo "======================================================================"
  echo "  LINK PARA O PROFESSOR:  $LINK"
  echo "  Código das ações no site: $CODIGO"
  echo "======================================================================"
else
  echo "O túnel não respondeu em 30 s (o celular tem internet?). Veja $LOG"
fi
echo
python servidor.py --modo ruido --codigo "$CODIGO"

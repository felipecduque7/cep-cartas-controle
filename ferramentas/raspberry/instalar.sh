#!/usr/bin/env bash
# Instala o CEP remoto no Raspberry Pi (Raspberry Pi OS / Debian):
#   - dependências do Python pelo apt (sem pip);
#   - cloudflared, para o acesso remoto pela internet;
#   - dois serviços que iniciam sozinhos ao ligar o Pi: o servidor do CEP e o túnel.
#
# Uso, dentro da pasta do projeto:
#   bash ferramentas/raspberry/instalar.sh            (código das ações: 2026)
#   bash ferramentas/raspberry/instalar.sh 4321       (outro código)
set -euo pipefail

CODIGO="${1:-2026}"
PASTA="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
USUARIO="$(id -un)"
PYTHON="$(command -v python3)"

echo "== 1/4 Dependências do Python =="
sudo apt-get update
sudo apt-get install -y python3-numpy python3-matplotlib python3-reportlab python3-serial curl

echo "== 2/4 cloudflared (túnel de acesso remoto) =="
if ! command -v cloudflared >/dev/null 2>&1; then
  ARQ="$(dpkg --print-architecture)"            # arm64, armhf ou amd64
  curl -fL -o /tmp/cloudflared.deb \
    "https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-${ARQ}.deb"
  sudo dpkg -i /tmp/cloudflared.deb
  rm -f /tmp/cloudflared.deb
fi
cloudflared --version

echo "== 3/4 Serviços =="
sudo tee /etc/systemd/system/cep-servidor.service >/dev/null <<EOF
[Unit]
Description=CEP remoto em malha fechada (servidor.py)
After=network-online.target
Wants=network-online.target

[Service]
User=${USUARIO}
WorkingDirectory=${PASTA}
ExecStart=${PYTHON} ${PASTA}/servidor.py --codigo ${CODIGO}
Environment=PYTHONUNBUFFERED=1
Restart=on-failure
RestartSec=5
TimeoutStopSec=60

[Install]
WantedBy=multi-user.target
EOF

sudo tee /etc/systemd/system/cep-tunel.service >/dev/null <<EOF
[Unit]
Description=Túnel da Cloudflare para o painel do CEP
After=network-online.target cep-servidor.service
Wants=network-online.target

[Service]
User=${USUARIO}
ExecStart=$(command -v cloudflared) tunnel --no-autoupdate --url http://localhost:8000
Restart=always
RestartSec=10

[Install]
WantedBy=multi-user.target
EOF

sudo systemctl daemon-reload
sudo systemctl enable --now cep-servidor.service cep-tunel.service

echo "== 4/4 Endereços =="
sleep 15
echo "IP do Raspberry Pi (vai no firmware do ESP32): $(hostname -I | awk '{print $1}')"
echo "  SERVIDOR = \"http://$(hostname -I | awk '{print $1}'):8000/medicoes\""
echo "Link público do painel (mande para o professor):"
bash "${PASTA}/ferramentas/raspberry/link.sh" || echo "  ainda não apareceu; rode: bash ferramentas/raspberry/link.sh"
echo "Código das ações na planta: ${CODIGO}"

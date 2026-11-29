#!/data/data/com.termux/files/usr/bin/bash
# Prepara o celular Android (Termux): Python com as bibliotecas do projeto (Projeto II, SBC) e o
# cloudflared (acesso remoto dos Projetos I e II). Rode uma vez, dentro da pasta do projeto:
#   bash ferramentas/android/instalar.sh
set -e

pkg update -y
# nomes conferidos no repositório oficial do Termux (termux-packages) em 29/11/2026
pkg install -y python git curl python-numpy python-pillow matplotlib cloudflared
# reportlab é Python puro; a versão 4 aceita qualquer Pillow >= 9 (a 5 exige Pillow 13)
pip install "reportlab>=4,<5"

termux-setup-storage || true      # permite copiar o relatório PDF para a pasta Download do celular

python -c "import numpy, matplotlib, reportlab; print('Bibliotecas do Python: ok')"
cloudflared --version
echo "Pronto."
echo "  Projeto II (CEP no celular):        bash ferramentas/android/iniciar.sh"
echo "  Projeto I (site no Cardputer):      bash ferramentas/android/tunel.sh IP_DO_CARDPUTER"

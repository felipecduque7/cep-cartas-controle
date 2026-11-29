# Projeto II: CEP remoto no Raspberry Pi

O CEP completo roda num **Raspberry Pi** (SBC). O ESP32 do Projeto I faz o papel de MCU:
mede a temperatura da estufa, manda cada subgrupo ao Pi e aplica o que o Pi decide. O site
fica no Pi e é aberto pela internet, pelo professor, num link HTTPS.

```
 ESP32 (sensor + aquecedor + ventoinha)          Raspberry Pi (SBC)                       Internet
 firmware/esp32_estufa_remoto  ──subgrupo──►  servidor.py: CEP X-barra e R,  ──túnel──►  https://....trycloudflare.com
                               ◄──PWM, ventoinha, parada──  painel, relatório PDF                (celular do professor)
            └──────── roteador do celular (rede SBC-MCU, com internet) ────────┘
```

Como cada requisito da entrega é atendido:

| Requisito | Onde está |
|---|---|
| CEP completo embarcado num SBC | `servidor.py` roda no Pi com o pacote `cep`: calibração com revisão, regras 1 a 4 e tendência, ajuste do processo e relatório PDF. O menu (`main.py`) também roda no Pi. |
| Rede SBC-MCU, com o MCU lendo os dados | o ESP32 envia subgrupos de 5 leituras por HTTP ao Pi e recebe as decisões na resposta |
| Acesso remoto, sem cabo nem rede local | túnel da Cloudflare no próprio Pi, com link HTTPS público |
| CEP de uma variável em tempo real | o painel mostra a leitura do sensor e as cartas X-barra e R com os limites, atualizando a cada 2 s |
| Ações na planta, automáticas ou não | automática: o CEP corrige o PWM do aquecedor quando a carta sinaliza. Manual (botões): ventoinha, parada de emergência e recalibrar, protegidos por código |

## 1. Preparar o Raspberry Pi (uma vez)

Serve qualquer Pi 3, 4, 5 ou Zero 2 W.

1. No PC, abra o **Raspberry Pi Imager** e grave o **Raspberry Pi OS Lite (64-bit)** no cartão.
   Na engrenagem de configurações:
   - nome do host: `cep-pi`;
   - usuário e senha;
   - **WiFi: o roteador do celular** (2,4 GHz);
   - **SSH ativado**.
2. Ligue o roteador do celular e depois o Pi. Do PC, ligado ao mesmo roteador: `ssh usuario@cep-pi.local`.
3. No Pi:
   ```
   sudo apt-get update && sudo apt-get install -y git
   git clone https://github.com/felipecduque7/cep-cartas-controle
   cd cep-cartas-controle
   bash ferramentas/raspberry/instalar.sh 4321
   ```
   O `4321` é o código que o site pede antes das ações na planta; escolha o seu. O script:
   - instala as dependências pelo `apt`;
   - instala o `cloudflared`;
   - cria dois serviços que iniciam sozinhos sempre que o Pi liga: o servidor do CEP e o túnel.

   No fim, ele mostra o **IP do Pi** e o **link público**.
4. No sketch `esp32_estufa_remoto`, preencha `WIFI_SSID` e `WIFI_SENHA` com o roteador do celular
   e `SERVIDOR = "http://IP_DO_PI:8000/medicoes"`. Grave no ESP32.

## 2. No dia da apresentação

1. Ligue o roteador do celular, depois o Pi e o ESP32. Espere uns 2 minutos.
2. Pegue o link: `ssh usuario@cep-pi.local` e `bash cep-cartas-controle/ferramentas/raspberry/link.sh`.
   O link muda toda vez que o Pi reinicia.
3. Mande o link para o professor. Ele abre no celular dele, pelo 4G.
4. Roteiro:
   - **Leitura em tempo real:** a temperatura e as cartas X-barra e R se atualizando.
   - **CEP completo no Pi:** as fases de aquecimento, calibração (limites revisados) e acompanhamento.
   - **Ação automática:** quando a carta sinaliza, o PWM muda e aparece na tabela de decisões.
   - **Ação manual:** o professor aperta **Ligar ventoinha** (código). A estufa esfria, a carta
     sinaliza, o aquecedor compensa e a temperatura volta. Depois, **Parada de emergência**.
   - **Relatório:** o botão gera o PDF com a calibração, as cartas, os ajustes e as ações pelo site.

**Ensaio:** abra o link no seu celular **com o WiFi desligado**. Se abrir, o acesso remoto está certo.

## 3. Comandos úteis no Pi

| Para | Comando |
|---|---|
| ver o link público | `bash ferramentas/raspberry/link.sh` |
| ver as decisões ao vivo | `journalctl -u cep-servidor -f` |
| reiniciar do zero (nova sessão e novo relatório) | `sudo systemctl restart cep-servidor` |
| parar tudo (gera o relatório PDF) | `sudo systemctl stop cep-servidor cep-tunel` |
| onde fica o relatório | `saida_malha/relatorio_.../relatorio.pdf` |
| copiar o relatório para o PC | `scp usuario@cep-pi.local:cep-cartas-controle/saida_malha/relatorio_*/relatorio.pdf .` |
| testar sem o ESP32 | `python3 ferramentas/simulador_esp32.py --continuo --intervalo 5` |
| atualizar o código | `git pull && sudo systemctl restart cep-servidor` |

## 4. Se algo der errado

- **O link não abre:** confira se o roteador do celular tem internet. Depois:
  `sudo systemctl restart cep-tunel` e `bash ferramentas/raspberry/link.sh`. O link muda.
- **O painel abre, mas "Aguardando o primeiro subgrupo":** o ESP32 não está chegando ao Pi. No
  Monitor Serial do ESP32, veja se ele conectou ao WiFi e se o endereço `SERVIDOR` tem o IP
  atual do Pi (`hostname -I`). O IP pode mudar se o roteador do celular mudar.
- **Sem o ESP32 em mãos:** o simulador roda no próprio Pi e o painel funciona igual. Ele serve
  como plano B da apresentação, deixando claro que os dados são simulados.

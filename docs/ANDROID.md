# Projeto II: CEP remoto com Cardputer e celular Android

Esta montagem não precisa de nenhuma peça além do **M5Stack Cardputer** e de um **celular Android**.

- **MCU:** o Cardputer mede o **ruído ambiente** pelo microfone interno e mostra a situação na
  tela. No alarme, toca um bipe.
- **SBC:** o celular roda o `servidor.py` no **Termux**: o CEP completo, o site e o relatório PDF.
  O mesmo celular faz o roteador WiFi (a rede SBC-MCU) e o túnel de acesso remoto.
- **Acesso remoto:** um link `https://....trycloudflare.com` que o professor abre no celular
  dele, pelo 4G.

```
 Cardputer (microfone, tela, alto-falante)          Celular Android (Termux)                    Internet
 firmware/cardputer_ruido_remoto ──subgrupo──►  servidor.py --modo ruido: CEP X-barra e R ──túnel──► link HTTPS
                                 ◄──situação, alarme, bipe──  site em tempo real, relatório PDF      (professor)
            └──────────── roteador do próprio celular (rede SBC-MCU) ─────────────┘
```

> **Confirme com o professor** que o celular conta como SBC ("RASP, similares"). Por dentro, é
> um computador Linux ARM, como o Raspberry Pi. Se ele não aceitar, o mesmo servidor roda
> num Raspberry Pi sem mudar nada ([RASPBERRY.md](RASPBERRY.md)).

## Como cada requisito é atendido

| Requisito | Onde está |
|---|---|
| CEP completo embarcado no SBC | `servidor.py --modo ruido` no Termux: calibração da X-barra e R com revisão dos limites, regras 1 a 4 e tendência, relatório PDF |
| MCU lendo os dados e enviando ao SBC | o Cardputer mede o nível de som de cada segundo (dB) e envia, a cada 5 s, um subgrupo de 5 leituras |
| Acesso remoto, sem cabo nem rede local | túnel da Cloudflare no próprio celular, com link HTTPS público |
| CEP de uma variável de ambiente em tempo real | ruído ambiente (dB), com as cartas X-barra e R atualizando a cada 2 s no site |
| Ações em planta, automáticas ou não | **automática:** no alarme, o Cardputer acende a tela em vermelho e toca o bipe. **Pelo site:** tocar aviso sonoro, silenciar alarmes, pausar a medição e recalibrar (com código) |

## 1. Celular (uma vez)

1. Instale o **Termux pelo F-Droid**. A versão da Play Store está desatualizada.
2. No Termux:
   ```
   pkg install -y git
   git clone https://github.com/felipecduque7/cep-cartas-controle
   cd cep-cartas-controle
   bash ferramentas/android/instalar.sh
   ```
   Isso instala o Python, as bibliotecas e o `cloudflared`. Demora alguns minutos.
3. Nas configurações do Android, desative a **otimização de bateria** do Termux.

## 2. Cardputer (uma vez)

1. No Arduino IDE:
   - **Preferências → URLs adicionais:** `https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json`
   - **Gerenciador de Placas:** instale o **M5Stack**.
   - **Gerenciador de Bibliotecas:** instale o **M5Cardputer** (ele instala o M5Unified e o M5GFX junto) e o **ArduinoJson** (versão 7).
2. Abra `firmware/cardputer_ruido_remoto`. Preencha `WIFI_SSID` e `WIFI_SENHA` com o **roteador do
   próprio celular**. Deixe `SERVIDOR` vazio: o Cardputer acha o celular sozinho, porque ele é o
   gateway da rede.
3. Escolha a placa **M5Cardputer**, a porta COM, e clique em Carregar.

## 3. No dia da apresentação

1. Ligue o **roteador do celular** com os **dados móveis ligados**.
2. No Termux: `cd cep-cartas-controle && bash ferramentas/android/iniciar.sh 4321`
   (o `4321` é o código dos botões).
3. Aparece **LINK PARA O PROFESSOR**. Mande esse link para ele.
4. Ligue o Cardputer. A tela mostra o nível de som a cada segundo e, depois de 20 subgrupos
   (uns **100 s**), os limites LIC, LC e LSC.
5. Roteiro:
   - **Calibração (Fase I):** deixe a sala no barulho "normal" por uns 2 minutos. Os limites
     aparecem no site e no Cardputer. Se alguém falar alto bem nessa hora, aperte **Recalibrar**.
   - **Monitoramento (Fase II):** o professor vê no celular dele as cartas X-barra e R se atualizando.
   - **Pico isolado:** uma **palma** perto do Cardputer muda uma única leitura de 1 s. O ponto
     daquele subgrupo dispara na **carta R**, porque a amplitude passa do LSC, e geralmente também
     puxa a média para cima. No subgrupo seguinte, tudo volta ao normal: é uma causa especial pontual.
   - **Mudança de nível:** alguém **fala alto** perto do Cardputer por uns 15 s. Vários subgrupos
     seguidos ficam acima do LSC da **carta X-barra**, com a amplitude normal na carta R: o nível
     mudou, não a variabilidade.
   - Nos dois casos, o site e a tela ficam vermelhos e o Cardputer **apita** no início do alarme
     (ação automática).
   - **Ações pelo site:** o professor aperta **Tocar aviso sonoro** e o Cardputer apita.
     **Silenciar alarmes** e **Pausar medição** mostram o comando chegando ao MCU.
   - **Relatório:** o botão gera o PDF com a calibração, as cartas, os alarmes e as ações.
6. No fim, use Ctrl+C no Termux. Para copiar o PDF para a pasta Download:
   `cp saida_malha/relatorio_*/relatorio.pdf ~/storage/downloads/`

**Ensaios antes do dia:**
- Abra o link num **outro** celular, com o WiFi desligado. Se abrir, o acesso remoto está certo.
- Deixe o Cardputer 3 minutos numa sala com o barulho normal, depois da calibração, e conte os
  alarmes. Se aparecerem vários sem motivo, me mande a tela e os números (LIC, LC, LSC e R) para
  ajustarmos o tamanho da leitura.

## 4. Teclas e tela do Cardputer

- **S:** liga e desliga o bipe local, sem mexer no site.
- **B:** toca um bipe de teste (entre duas leituras).
- **Fundo da tela:** preto = normal, laranja = alerta (regras 2 a 4 ou tendência),
  vermelho = alarme, cinza = medição em pausa.
- **Última linha:** o IP do Cardputer e o endereço do servidor. Se aparecer "SEM SERVIDOR",
  o `iniciar.sh` não está rodando no celular.

## 5. Testar sem o Cardputer

No Termux, abra uma segunda sessão (deslize da esquerda → New session) e rode:
```
cd cep-cartas-controle
python ferramentas/simulador_esp32.py --modo ruido --continuo --intervalo 5
```
O simulador faz o papel do Cardputer. No subgrupo 100, "começa uma conversa" (+8 dB) e a
carta dá alarme.

## 6. Limitações para comentar

- O nível em dB é **relativo** ao microfone do Cardputer, não é um decibelímetro calibrado.
  Para o CEP isso não importa: os limites saem da própria calibração.
- Ruído de sala não é estacionário (portas, conversas, ar-condicionado). Por isso cada leitura é o
  nível de **1 segundo** e o subgrupo cobre 5 s: a amplitude dentro do subgrupo já inclui a variação
  normal da sala, e os limites não ficam estreitos demais. Com leituras curtas (100 ms), a sala
  "normal" disparava alarmes. Mesmo assim, os limites são recalibrados a cada sessão, e o botão
  **Recalibrar** existe.
- O microfone e o alto-falante do Cardputer não funcionam juntos. Durante o bipe, de cerca de
  meio segundo, a medição pausa, e o próprio bipe não entra na carta.

# Projeto I: servidor embarcado no Cardputer

O **M5Stack Cardputer** (ESP32-S3) é o servidor. Ele mede o ruído ambiente pelo microfone, faz
o CEP do ruído e serve o site com a leitura do sensor, as cartas X-barra e R em tempo real e
botões que agem na planta. O celular Android faz só duas coisas: é o roteador WiFi e abre o
túnel que deixa o site do Cardputer acessível pela internet.

```
 celular do professor (4G) ──HTTPS──► Cloudflare ──túnel──► cloudflared (Termux) ──HTTP──► Cardputer
                                                             no celular-roteador            servidor web + CEP
```

> **Confirme com o professor** que o túnel vale como "acesso remoto, sem rede local". O site e o
> CEP rodam no Cardputer; o túnel só repassa os acessos de quem está fora da rede.

## Como cada requisito é atendido

| Requisito | Onde está |
|---|---|
| Servidor HTTP embarcado no MCU | `firmware/cardputer_cep_embarcado`: `WebServer` do ESP32 servindo `/` (o site), `/dados` (JSON) e `/acao` (botões) |
| Acesso remoto para o professor | link `https://....trycloudflare.com`, aberto no celular dele pelo 4G |
| Leitura de um sensor no site | nível de ruído (dB) do microfone, atualizado a cada segundo, mais as cartas X-barra e R dos subgrupos |
| Botão que age na planta | **Tocar aviso sonoro** (o alto-falante apita), **Enviar mensagem para a tela**, **Silenciar alarmes**, **Recalibrar**. Todos pedem código. |
| Extra: ação automática | no alarme do CEP, a tela fica vermelha, o LED acende em vermelho e o alto-falante apita |

O CEP embarcado (`cep_embarcado.h`, classe `MonitorCEP`) faz:
- a calibração com retirada dos pontos fora e revisão dos limites;
- as regras 1 a 4 e a tendência na carta X-barra, e a regra 1 na carta R.

Os testes do repositório comparam o C++ com o `servidor.py --modo ruido`, subgrupo a subgrupo:
**a classificação é idêntica** (normal, alerta e alarme, inclusive depois de recalibrar).

## 1. Preparar (uma vez)

**Celular:** instale o Termux pelo F-Droid e rode a instalação (a mesma do Projeto II):
```
pkg install -y git
git clone https://github.com/felipecduque7/cep-cartas-controle
cd cep-cartas-controle
bash ferramentas/android/instalar.sh
```

**Cardputer:**
1. No Arduino IDE:
   - placa: pacote **M5Stack**, com a URL
     `https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json`;
   - bibliotecas: **M5Cardputer** e **ArduinoJson** (versão 7).
2. Abra `firmware/cardputer_cep_embarcado` e preencha no início do arquivo:
   - `REDE` e `SENHA`: o **roteador do celular**, que precisa ser de 2,4 GHz;
   - `CODIGO_ACOES`: o código dos botões.
3. Placa **M5Cardputer**, porta COM e Carregar. O Monitor Serial (115200) mostra o IP e o comando do túnel.

## 2. No dia da apresentação

1. Ligue o **roteador do celular** com os **dados móveis ligados**.
2. Ligue o Cardputer. Na parte de baixo da tela aparece `site: http://192.168.x.y`.
3. No Termux: `cd cep-cartas-controle && bash ferramentas/android/tunel.sh 192.168.x.y`
   (com o IP da tela). O script confere se o Cardputer responde e mostra **LINK PARA O PROFESSOR**.
4. Mande o link. O professor abre no celular dele.
5. Roteiro:
   - **Servidor no MCU:** mostre o rodapé do site ("servidor HTTP rodando no ESP32-S3") e o
     `/dados`: são os números que o Cardputer calcula.
   - **Calibração:** nos primeiros 100 s (20 subgrupos de 5 s), a tela mostra `CALIB x/20`.
     Mantenha o barulho normal da sala.
   - **Sensor ao vivo:** a leitura muda a cada segundo, na tela e no site.
   - **Causa especial:** uma palma gera um pico (carta R); falar alto por uns 15 s muda o nível
     (carta X-barra). A tela e o site ficam vermelhos e o Cardputer apita.
   - **Botões:**
     - o professor manda uma mensagem e ela aparece na tela do Cardputer;
     - **Tocar aviso sonoro** faz o Cardputer apitar;
     - **Silenciar alarmes** e **Recalibrar** mostram o comando chegando ao MCU.

**Ensaio:** abra o link num **outro** celular, com o WiFi desligado.

## 3. Teclas e tela

- **S:** liga e desliga o bipe automático.
- **B:** bipe de teste.
- **R:** recalibra. Use com a sala no barulho normal.
- **Fundo da tela:** preto = normal ou calibrando, laranja = alerta, vermelho = alarme.
- **LED:** azul = calibrando, verde = normal, laranja = alerta, vermelho = alarme.
- **Faixa azul:** a mensagem enviada pelo site, que fica 30 s na tela.
- **Hora no registro de ações:** vem da internet (horário de Brasília). Sem internet, aparece
  o tempo desde que ligou (`+mm:ss`).

## 4. Se algo der errado

- **`tunel.sh` diz que o Cardputer não respondeu:** confira se o IP é o da tela e se o
  Cardputer está no roteador **deste** celular. Ele só fala com quem está na mesma rede.
- **A tela mostra "sem WiFi":** o nome ou a senha da rede estão errados, ou o roteador está em 5 GHz.
  Sem rede, o Cardputer cria a rede própria **CEP-Cardputer** (senha `cep12345`), com o site em
  `http://192.168.4.1`. Isso serve para testar na bancada, mas não vale como acesso remoto.
- **O link parou de abrir:** rode o `tunel.sh` de novo. O link muda a cada vez.

## 5. Limitações para comentar

- O nível em dB é **relativo** ao microfone, não é um decibelímetro calibrado. Os limites saem da
  calibração do próprio ambiente.
- O microfone e o alto-falante não funcionam juntos: durante um bipe (menos de 1 s), a medição pausa.
- O `WebServer` do ESP32 atende um pedido por vez, entre os blocos de 100 ms da medição. Por isso
  a página e os botões podem levar alguns décimos de segundo para responder.

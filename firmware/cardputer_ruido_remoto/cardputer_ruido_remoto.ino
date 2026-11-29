// =====================================================================================
// CEP REMOTO do ruído ambiente – M5Stack Cardputer (ou Cardputer ADV) como MCU
//
// O Cardputer mede o nível de som da sala pelo microfone interno (uma leitura = nível
// equivalente de 1 s de áudio, em dB), junta 5 leituras num subgrupo (um a cada 5 s) e envia
// ao servidor.py, que roda
// no SBC (o celular Android com Termux, ou um Raspberry Pi) com --modo ruido. O servidor
// faz o CEP completo (carta X-barra e R) e responde com a situação: normal, alerta ou alarme.
// O Cardputer mostra tudo na tela e toca um bipe no alarme: é a ação na planta.
//
// Teclas: S liga/desliga o bipe local · B toca um bipe de teste (entre duas leituras).
//
// Bibliotecas (Arduino IDE > Gerenciador de Bibliotecas): M5Cardputer (instala M5Unified e
// M5GFX junto) e ArduinoJson 7. Placa: pacote "M5Stack" > "M5Cardputer".
// =====================================================================================

#include <M5Cardputer.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <math.h>

// ---------------- CONFIGURE AQUI ----------------
const char* WIFI_SSID = "NOME_DO_ROTEADOR_DO_CELULAR";
const char* WIFI_SENHA = "SENHA_DO_ROTEADOR";
// Vazio: o servidor é o próprio celular que faz o roteador (o "gateway" da rede), na porta
// abaixo. Se o servidor estiver em outro aparelho, escreva o endereço completo, por exemplo
// "http://192.168.0.10:8000/medicoes".
const char* SERVIDOR = "";
const int PORTA = 8000;

const int N = 5;                          // leituras por subgrupo (igual ao --n do servidor)
const uint32_t TAXA = 16000;              // amostras de áudio por segundo
const size_t AMOSTRAS = 1600;             // bloco de 100 ms
// Leitura = nível equivalente (Leq) de 10 blocos = 1 s. Leituras de 1 s seguidas espalham o
// subgrupo por 5 s: a amplitude dentro do subgrupo passa a refletir a variação normal da sala,
// e os limites não ficam estreitos demais (com leituras de 100 ms a sala "normal" dava alarme).
const int BLOCOS_POR_LEITURA = 10;
// -------------------------------------------------

static int16_t audio[AMOSTRAS];
float subgrupo[N];
int lidas = 0;
String urlServidor;
bool descartarBloco = true;               // o primeiro bloco depois de ligar o microfone é descartado

// Última resposta do servidor
String fase = "conectando";
String acao = "-";
String motivo = "";
float media = NAN, ultimaLeitura = NAN, lic = NAN, lc = NAN, lsc = NAN;
bool alarme = false, alarmeAnterior = false, silenciado = false, pausa = false;
bool bipeLocal = true;
int falhas = 0;

// Grava um bloco de 100 ms e soma os quadrados do áudio sem a componente contínua.
bool gravarBloco(double& quadrados) {
  if (!M5Cardputer.Mic.record(audio, AMOSTRAS, TAXA)) return false;
  while (M5Cardputer.Mic.isRecording()) delay(1);
  double soma = 0;
  for (size_t i = 0; i < AMOSTRAS; i++) soma += audio[i];
  double continua = soma / AMOSTRAS;
  for (size_t i = 0; i < AMOSTRAS; i++) {
    double d = audio[i] - continua;
    quadrados += d * d;
  }
  return true;
}

void teclado();

// Nível equivalente de 1 s em dB (relativo ao ADC do microfone, não é decibelímetro calibrado).
float medirNivel() {
  if (descartarBloco) {                   // transitório logo depois de ligar o microfone
    double lixo = 0;
    gravarBloco(lixo);
    descartarBloco = false;
  }
  double quadrados = 0;
  int blocos = 0;
  for (int b = 0; b < BLOCOS_POR_LEITURA; b++) {
    if (gravarBloco(quadrados)) blocos++;
    M5Cardputer.update();
    teclado();
  }
  if (blocos == 0) return NAN;
  return 10.0f * log10f((float)(quadrados / ((double)blocos * AMOSTRAS)) + 1.0f);
}

// O microfone e o alto-falante não funcionam ao mesmo tempo no Cardputer: troca um pelo outro.
void bipe(int vezes, float frequencia) {
  M5Cardputer.Mic.end();
  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(220);
  for (int i = 0; i < vezes; i++) {
    M5Cardputer.Speaker.tone(frequencia, 150);
    while (M5Cardputer.Speaker.isPlaying()) delay(1);
    delay(90);
  }
  M5Cardputer.Speaker.end();
  M5Cardputer.Mic.begin();
  descartarBloco = true;
}

void desenhar() {
  auto& tela = M5Cardputer.Display;
  uint16_t fundo = pausa ? TFT_DARKGREY : (alarme ? TFT_RED : (acao == "alerta" ? TFT_ORANGE : TFT_BLACK));
  tela.startWrite();
  tela.fillScreen(fundo);
  tela.setTextColor(TFT_WHITE, fundo);
  tela.setTextDatum(top_left);
  tela.setTextSize(1);
  tela.setFont(&fonts::Font2);
  tela.drawString("CEP remoto - ruido ambiente", 4, 2);
  tela.setFont(&fonts::Font4);
  char texto[64];
  if (isnan(ultimaLeitura)) snprintf(texto, sizeof texto, "-- dB");
  else snprintf(texto, sizeof texto, "%.1f dB", ultimaLeitura);
  tela.drawString(texto, 4, 20);
  tela.setFont(&fonts::Font2);
  snprintf(texto, sizeof texto, "leitura %d/%d   media %.1f dB", lidas, N, isnan(media) ? 0.0f : media);
  tela.drawString(texto, 4, 50);
  if (!isnan(lc)) {
    snprintf(texto, sizeof texto, "LIC %.1f  LC %.1f  LSC %.1f", lic, lc, lsc);
    tela.drawString(texto, 4, 68);
  }
  const char* situacao = pausa ? "EM PAUSA" : (alarme ? "ALARME" : (acao == "alerta" ? "ALERTA" : "NORMAL"));
  if (fase == "calibracao" && !pausa) situacao = "CALIBRANDO";
  if (fase == "conectando") situacao = "AGUARDANDO";
  if (falhas > 0) situacao = "SEM SERVIDOR";
  tela.setFont(&fonts::Font4);
  tela.drawString(situacao, 4, 86);
  tela.setFont(&fonts::Font0);
  // Font0: 6 px por caractere, cabem ~39 por linha
  snprintf(texto, sizeof texto, "bipe %s%s  S:bipe B:teste", bipeLocal ? "on" : "off",
           silenciado ? " (site mudo)" : "");
  tela.drawString(texto, 4, 116);
  if (WiFi.status() == WL_CONNECTED) {
    const char* u = urlServidor.c_str();           // mostra só o endereço do servidor, sem http:// e caminho
    if (!strncmp(u, "http://", 7)) u += 7;
    char host[32];
    snprintf(host, sizeof host, "%s", u);
    char* barra = strchr(host, '/');
    if (barra) *barra = 0;
    snprintf(texto, sizeof texto, "%s > %s", WiFi.localIP().toString().c_str(), host);
  } else {
    snprintf(texto, sizeof texto, "sem WiFi: %s", WIFI_SSID);
  }
  tela.drawString(texto, 4, 126);
  tela.endWrite();
}

void conectarWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_SENHA);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 15000) delay(250);
  if (WiFi.status() == WL_CONNECTED) {
    char url[96];
    if (strlen(SERVIDOR) > 0) snprintf(url, sizeof url, "%s", SERVIDOR);
    else snprintf(url, sizeof url, "http://%s:%d/medicoes", WiFi.gatewayIP().toString().c_str(), PORTA);
    urlServidor = url;
    Serial.printf("WiFi ok. IP %s, servidor %s\n", WiFi.localIP().toString().c_str(), urlServidor.c_str());
  }
}

bool enviarSubgrupo() {
  conectarWiFi();
  if (WiFi.status() != WL_CONNECTED) return false;
  JsonDocument pedido;
  pedido["dispositivo"] = "cardputer-ruido";
  pedido["pwm"] = 0;
  JsonArray valores = pedido["subgrupo"].to<JsonArray>();
  for (int i = 0; i < N; i++) valores.add(roundf(subgrupo[i] * 10.0f) / 10.0f);
  String corpo;
  serializeJson(pedido, corpo);

  HTTPClient http;
  http.setTimeout(4000);
  if (!http.begin(urlServidor)) return false;
  http.addHeader("Content-Type", "application/json");
  int codigo = http.POST(corpo);
  String texto = codigo > 0 ? http.getString() : String();
  http.end();
  if (codigo != 200) {
    Serial.printf("Servidor respondeu %d %s\n", codigo, texto.c_str());
    return false;
  }
  JsonDocument r;
  if (deserializeJson(r, texto)) return false;
  fase = (const char*)(r["fase"] | "?");
  acao = (const char*)(r["acao"] | "-");
  motivo = (const char*)(r["motivo"] | "");
  media = r["media"] | NAN;
  lic = r["lic"] | NAN;
  lc = r["lc"] | NAN;
  lsc = r["lsc"] | NAN;
  alarme = r["alarme"] | false;
  silenciado = r["silenciado"] | false;
  pausa = r["pausa"] | false;
  bool aviso = r["aviso"] | false;
  Serial.printf("[%s] %s | %s\n", fase.c_str(), acao.c_str(), motivo.c_str());

  // Ações na planta: o bipe pedido pelo site e o bipe automático no início de um alarme.
  if (aviso) bipe(1, 1500);
  if (alarme && !alarmeAnterior && !silenciado && bipeLocal) bipe(3, 2500);
  alarmeAnterior = alarme;
  return true;
}

void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  Serial.begin(115200);
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setBrightness(120);
  M5Cardputer.Speaker.end();              // o microfone fica ligado; o alto-falante só no bipe
  M5Cardputer.Mic.begin();
  desenhar();
  conectarWiFi();
  desenhar();
}

// Teclas: só marcam o que fazer; o bipe de teste toca entre duas leituras, sem cortar a medição.
bool testePendente = false;
void teclado() {
  if (!M5Cardputer.Keyboard.isChange()) return;
  if (M5Cardputer.Keyboard.isKeyPressed('s')) bipeLocal = !bipeLocal;
  if (M5Cardputer.Keyboard.isKeyPressed('b')) testePendente = true;
}

void loop() {
  float nivel = medirNivel();             // ~1 s
  if (testePendente) {
    testePendente = false;
    bipe(1, 1000);
  }
  if (isnan(nivel)) return;
  ultimaLeitura = nivel;
  subgrupo[lidas++] = nivel;
  if (lidas >= N) {
    lidas = 0;
    if (enviarSubgrupo()) falhas = 0;
    else falhas++;
  }
  desenhar();                             // a tela mostra cada leitura de 1 s
}

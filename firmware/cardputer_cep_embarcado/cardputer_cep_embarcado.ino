// =====================================================================================
// PROJETO I – Servidor HTTP embarcado no MCU: M5Stack Cardputer (ou Cardputer ADV)
//
// O próprio Cardputer (ESP32-S3) mede o ruído ambiente pelo microfone, faz o CEP do ruído
// (carta X-barra e R, com calibração e regras de alerta – cep_embarcado.h, a mesma lógica do
// servidor.py) e serve o site: leitura do sensor, cartas em tempo real e botões que agem na
// planta (bipe, silenciar, mensagem na tela, recalibrar). Ações automáticas: no alarme, a tela
// fica vermelha, o LED acende em vermelho e o alto-falante apita.
//
// Acesso remoto: o Cardputer entra no roteador do celular; no celular, o Termux roda
//   bash ferramentas/android/tunel.sh IP_DO_CARDPUTER
// e mostra o link https://....trycloudflare.com para o professor abrir pela internet.
//
// Teclas: S liga/desliga o bipe · B bipe de teste · R recalibra (faça com a sala em silêncio).
//
// Bibliotecas (Arduino IDE > Gerenciador de Bibliotecas): M5Cardputer (instala M5Unified e
// M5GFX) e ArduinoJson 7. Placa: pacote "M5Stack" > "M5Cardputer". O arquivo cep_embarcado.h
// precisa ficar nesta mesma pasta.
// =====================================================================================

#include <M5Cardputer.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>
#include "cep_embarcado.h"

// ---------------- CONFIGURE AQUI ----------------
const char* REDE = "NOME_DO_ROTEADOR_DO_CELULAR";     // rede com internet (roteador do celular)
const char* SENHA = "SENHA_DO_ROTEADOR";
// Se não conseguir entrar na rede, o Cardputer cria a própria rede (só para testes de bancada):
// conecte-se a ela e abra http://192.168.4.1
const char* AP_NOME = "CEP-Cardputer";
const char* AP_SENHA = "cep12345";                     // mínimo de 8 caracteres
// Código pedido pela página antes das ações na planta (o link do túnel é público).
const char* CODIGO_ACOES = "2026";

const int N = 5;                                       // leituras por subgrupo
const int SUBGRUPOS_CALIBRACAO = 20;                   // 20 subgrupos de 5 s = 100 s de calibração
const uint32_t TAXA = 16000;                           // amostras de áudio por segundo
const size_t AMOSTRAS = 1600;                          // bloco de 100 ms
const int BLOCOS_POR_LEITURA = 10;                     // leitura = nível equivalente (Leq) de 1 s
const unsigned long MENSAGEM_MS = 30000;               // mensagem do site fica 30 s na tela
// -------------------------------------------------

WebServer servidor(80);
cep::MonitorCEP monitor;

static int16_t audio[AMOSTRAS];
float subgrupo[cep::N_MAX];
int lidas = 0;
float ultimaLeitura = NAN;
bool silenciado = false;        // sem bipe automático no alarme (site ou tecla S)
bool avisoPendente = false;     // bipe pedido pelo site, tocado entre duas leituras
bool alarmeAnterior = false;
bool descartarBloco = true;     // o primeiro bloco depois de ligar o microfone é descartado
bool modoAP = false;
char mensagemTela[48] = "";
unsigned long mensagemAte = 0;

struct RegistroAcao {
  char hora[10];
  char texto[64];
};
const int MAX_ACOES = 8;
RegistroAcao acoes[MAX_ACOES];
int nAcoes = 0;

// ------------------------------------------------------------------------------------
// Utilidades
// ------------------------------------------------------------------------------------
void horaAtual(char* destino, size_t tamanho) {
  struct tm agora;
  if (!modoAP && getLocalTime(&agora, 0)) {
    strftime(destino, tamanho, "%H:%M:%S", &agora);
  } else {                                             // sem internet: tempo desde que ligou
    unsigned long s = millis() / 1000;
    snprintf(destino, tamanho, "+%02lu:%02lu", s / 60, s % 60);
  }
}

void registrarAcao(const char* texto) {
  if (nAcoes == MAX_ACOES) {
    memmove(&acoes[0], &acoes[1], sizeof(RegistroAcao) * (MAX_ACOES - 1));
    nAcoes--;
  }
  horaAtual(acoes[nAcoes].hora, sizeof(acoes[nAcoes].hora));
  snprintf(acoes[nAcoes].texto, sizeof(acoes[nAcoes].texto), "%s", texto);
  nAcoes++;
  Serial.printf("Ação: %s\n", texto);
}

// A fonte da tela não tem acentos: troca as letras acentuadas mais comuns (UTF-8) por ASCII.
void paraAscii(const String& origem, char* destino, size_t tamanho) {
  static const char* de = "àáâãäçèéêëìíîïñòóôõöùúûüÀÁÂÃÄÇÈÉÊËÌÍÎÏÑÒÓÔÕÖÙÚÛÜ";
  static const char* para = "aaaaaceeeeiiiinooooouuuuAAAAACEEEEIIIINOOOOOUUUU";
  size_t j = 0;
  const char* s = origem.c_str();
  for (size_t i = 0; s[i] && j + 1 < tamanho; i++) {
    unsigned char c = (unsigned char)s[i];
    if (c >= 32 && c < 127) { destino[j++] = (char)c; continue; }
    if (c == 0xC3 && s[i + 1]) {                       // letras latinas acentuadas: 2 bytes
      char letra = '?';
      for (size_t k = 0, p = 0; de[k]; k += 2, p++) {
        if ((unsigned char)de[k] == 0xC3 && de[k + 1] == s[i + 1]) { letra = para[p]; break; }
      }
      destino[j++] = letra;
      i++;
    }
  }
  destino[j] = 0;
}

// ------------------------------------------------------------------------------------
// Sensor: microfone (nível equivalente de 1 s, em dB relativo ao ADC)
// ------------------------------------------------------------------------------------
void esperarGravacao() {
  while (M5Cardputer.Mic.isRecording()) {
    servidor.handleClient();                           // o site responde mesmo durante a medição
    delay(1);
  }
}

bool gravarBloco(double& quadrados) {
  if (!M5Cardputer.Mic.record(audio, AMOSTRAS, TAXA)) return false;
  esperarGravacao();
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

float medirLeitura() {
  double quadrados = 0;
  int blocos = 0;
  if (descartarBloco) {                                // transitório depois de ligar o microfone
    double lixo = 0;
    gravarBloco(lixo);
    descartarBloco = false;
  }
  for (int b = 0; b < BLOCOS_POR_LEITURA; b++) {
    if (gravarBloco(quadrados)) blocos++;
    M5Cardputer.update();
    teclado();
    servidor.handleClient();
  }
  if (blocos == 0) return NAN;
  return 10.0f * log10f((float)(quadrados / ((double)blocos * AMOSTRAS)) + 1.0f);
}

// O microfone e o alto-falante não funcionam ao mesmo tempo: troca um pelo outro.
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

// ------------------------------------------------------------------------------------
// Tela e LED
// ------------------------------------------------------------------------------------
const char* situacao() {
  if (monitor.fase == cep::CALIBRACAO) return "calibrando";
  if (monitor.ultima.acao == cep::ALARME) return "alarme";
  if (monitor.ultima.acao == cep::ALERTA) return "alerta";
  return "normal";
}

void atualizarLed() {
  const char* s = situacao();
  if (!strcmp(s, "alarme")) M5.Led.setAllColor(255, 0, 0);
  else if (!strcmp(s, "alerta")) M5.Led.setAllColor(255, 100, 0);
  else if (!strcmp(s, "calibrando")) M5.Led.setAllColor(0, 0, 255);
  else M5.Led.setAllColor(0, 160, 0);
}

// Tela de 240 x 135: Font0 tem 6 px por caractere (cabem ~39), Font2 ~7 px, Font4 ~14 px.
void desenhar() {
  auto& tela = M5Cardputer.Display;
  const char* s = situacao();
  uint16_t fundo = !strcmp(s, "alarme") ? TFT_RED : (!strcmp(s, "alerta") ? TFT_ORANGE : TFT_BLACK);
  char texto[64];
  tela.startWrite();
  tela.fillScreen(fundo);
  tela.setTextColor(TFT_WHITE, fundo);
  tela.setTextDatum(top_left);
  tela.setTextSize(1);
  tela.setFont(&fonts::Font2);
  tela.drawString("Projeto I - CEP do ruido", 4, 2);
  tela.setFont(&fonts::Font4);
  if (isnan(ultimaLeitura)) snprintf(texto, sizeof texto, "-- dB");
  else snprintf(texto, sizeof texto, "%.1f dB", ultimaLeitura);
  tela.drawString(texto, 4, 20);
  tela.setFont(&fonts::Font2);
  if (monitor.fase == cep::CALIBRACAO)
    snprintf(texto, sizeof texto, "CALIB %d/%d", SUBGRUPOS_CALIBRACAO - monitor.faltamCalibrar(),
             SUBGRUPOS_CALIBRACAO);
  else if (!strcmp(s, "alarme")) snprintf(texto, sizeof texto, "ALARME");
  else if (!strcmp(s, "alerta")) snprintf(texto, sizeof texto, "ALERTA");
  else snprintf(texto, sizeof texto, "NORMAL");
  tela.drawString(texto, 140, 26);
  if (monitor.fase == cep::ACOMPANHAMENTO) {
    snprintf(texto, sizeof texto, "X %.1f [%.1f ; %.1f] R<%.1f", monitor.ultima.media, monitor.lim.lic,
             monitor.lim.lsc, monitor.lim.rlsc);
    tela.drawString(texto, 4, 48);
  }
  snprintf(texto, sizeof texto, "leit %d/%d  alerta %d  alarme %d", lidas, N, monitor.alertas, monitor.alarmes);
  tela.drawString(texto, 4, 66);
  if (mensagemTela[0] && millis() < mensagemAte) {
    tela.fillRect(0, 84, tela.width(), 22, TFT_NAVY);
    tela.setTextColor(TFT_YELLOW, TFT_NAVY);
    if (tela.textWidth(mensagemTela) > tela.width() - 8) tela.setFont(&fonts::Font0);   // mensagem larga
    tela.drawString(mensagemTela, 4, 87);
    tela.setFont(&fonts::Font2);
    tela.setTextColor(TFT_WHITE, fundo);
  }
  tela.setFont(&fonts::Font0);
  if (modoAP) snprintf(texto, sizeof texto, "rede %s http://%s", AP_NOME, WiFi.softAPIP().toString().c_str());
  else if (WiFi.status() == WL_CONNECTED)
    snprintf(texto, sizeof texto, "site: http://%s", WiFi.localIP().toString().c_str());
  else snprintf(texto, sizeof texto, "sem WiFi: %s", REDE);
  tela.drawString(texto, 4, 112);
  snprintf(texto, sizeof texto, "S:bipe B:teste R:recalibrar%s", silenciado ? "  (mudo)" : "");
  tela.drawString(texto, 4, 124);
  tela.endWrite();
}

// ------------------------------------------------------------------------------------
// Site
// ------------------------------------------------------------------------------------
const char PAGINA[] PROGMEM = R"html(<!doctype html><html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><title>CEP no Cardputer</title>
<style>
:root{--f:#f6f6f3;--c:#fff;--t:#111;--m:#666;--b:#ddd;--a:#2a78d6;--v:#d03b3b;--l:#ec835a;--g:#0ca30c}
@media(prefers-color-scheme:dark){:root{--f:#141414;--c:#1e1e1e;--t:#eee;--m:#aaa;--b:#333}}
*{box-sizing:border-box}body{margin:0;padding:16px;background:var(--f);color:var(--t);font:15px/1.4 system-ui,sans-serif}
main{max-width:960px;margin:auto}h1{font-size:19px;margin:0 0 2px}.sub{color:var(--m);font-size:13px;margin:0 0 12px}
h2{font-size:16px;margin:16px 0 6px}.g{display:grid;grid-template-columns:repeat(auto-fit,minmax(140px,1fr));gap:10px}
.k{background:var(--c);border:1px solid var(--b);border-radius:10px;padding:10px}
.r{color:var(--m);font-size:12px}.v{font-size:20px;font-weight:600;overflow-wrap:break-word}
#e{margin:12px 0;padding:10px;border-radius:8px;background:var(--c);border-left:5px solid var(--g)}
#e.al{border-color:var(--v)}#e.at{border-color:var(--l)}
.cartas{display:grid;grid-template-columns:repeat(auto-fit,minmax(280px,1fr));gap:10px}
svg{width:100%;height:auto;display:block}polyline{fill:none;stroke:var(--a);stroke-width:1.8}
.lim{stroke:var(--v);stroke-dasharray:6 4}.lc{stroke:var(--m)}text{fill:var(--m);font-size:11px}
.acoes{display:flex;flex-wrap:wrap;gap:8px;align-items:center}
button,input{padding:10px 12px;border-radius:8px;border:1px solid var(--b);background:var(--c);color:var(--t);font:inherit}
button{cursor:pointer}button.on{background:var(--a);border-color:var(--a);color:#fff}input{flex:1;min-width:160px}
table{width:100%;border-collapse:collapse;font-size:13px}td,th{padding:5px 6px;border-bottom:1px solid var(--b);text-align:left}
</style></head><body><main>
<h1>CEP do ruído ambiente · servidor no Cardputer</h1>
<p class="sub">Servidor HTTP rodando no ESP32-S3 do Cardputer · sensor: microfone · atualiza a cada 2 s</p>
<div class="g">
<div class="k"><div class="r">Leitura atual (sensor)</div><div class="v" id="leitura">–</div></div>
<div class="k"><div class="r">Situação</div><div class="v" id="sit">–</div></div>
<div class="k"><div class="r">Média do subgrupo</div><div class="v" id="media">–</div></div>
<div class="k"><div class="r">Alertas / alarmes</div><div class="v" id="cont">–</div></div>
<div class="k"><div class="r">Alarmes sonoros</div><div class="v" id="som">–</div></div></div>
<div id="e">Carregando...</div>
<div class="cartas">
<div class="k"><div class="r" id="lx">Carta X-barra</div><svg id="gx" viewBox="0 0 640 220"></svg></div>
<div class="k"><div class="r" id="lr">Carta R</div><svg id="gr" viewBox="0 0 640 220"></svg></div></div>
<h2>Ações na planta</h2>
<div class="k"><div class="acoes">
<button onclick="agir({acao:'aviso'})">Tocar aviso sonoro</button>
<button id="bs" onclick="agir({acao:'silenciar',valor:estado.silenciado?'0':'1'})">Silenciar alarmes</button>
<button onclick="agir({acao:'recalibrar'})">Recalibrar</button></div>
<div class="acoes" style="margin-top:8px"><input id="txt" maxlength="30" placeholder="Mensagem para a tela do Cardputer (até 30 letras)">
<button onclick="agir({acao:'mensagem',texto:document.getElementById('txt').value})">Enviar para a tela</button></div>
<div class="r" id="msg" style="margin-top:8px">As ações pedem o código uma vez.</div></div>
<h2>Registro de ações (site, teclado e automáticas)</h2>
<div class="k"><table><thead><tr><th>Hora</th><th>Ação</th></tr></thead><tbody id="acs"></tbody></table></div>
<p class="r" id="rod"></p></main>
<script>
const $=i=>document.getElementById(i);let estado={silenciado:false},codigo='';
try{codigo=sessionStorage.getItem('codigo')||''}catch(e){}
const fx=(v,c=1)=>v==null?'–':Number(v).toFixed(c).replace('.',',');
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
function grafico(svg,vals,lim,marcar){if(vals.length<2){svg.innerHTML='';return}
 let vs=vals.slice();if(lim)vs=vs.concat([lim.lic,lim.lsc]);let a=Math.min(...vs),b=Math.max(...vs),f=(b-a)*.12||.5;a-=f;b+=f;
 const W=640,H=220,M=34,px=i=>M+i*(W-2*M)/(vals.length-1),py=v=>H-M/2-(v-a)*(H-M)/(b-a);let o='';
 if(lim)for(const[k,c,n]of[['lsc','lim','LSC'],['lc','lc','LC'],['lic','lim','LIC']]){const y=py(lim[k]).toFixed(1);
 o+=`<line class="${c}" x1="${M}" x2="${W-M}" y1="${y}" y2="${y}"/><text x="${W-M+4}" y="${+y+4}">${n}</text>`}
 o+=`<polyline points="${vals.map((v,i)=>px(i).toFixed(1)+','+py(v).toFixed(1)).join(' ')}"/>`;
 vals.forEach((v,i)=>{const fora=marcar(v);o+=`<circle cx="${px(i).toFixed(1)}" cy="${py(v).toFixed(1)}" r="${fora?4:2.5}" fill="${fora?'#d03b3b':'#2a78d6'}"/>`});
 svg.innerHTML=o}
function desenhar(d){const L=d.limites,cal=L.calibrado;
 $('leitura').textContent=fx(d.leitura)+' dB';
 const nomes={calibrando:'Calibrando',normal:'Normal',alerta:'Alerta',alarme:'Alarme'};
 $('sit').textContent=nomes[d.situacao]+(d.situacao==='calibrando'?` (faltam ${d.faltam})`:'');
 $('media').textContent=d.ultima.numero?fx(d.ultima.media)+' dB':'–';
 $('cont').textContent=d.alertas+' / '+d.alarmes;$('som').textContent=d.silenciado?'Silenciados':'Ativos';
 const e=$('e');e.className=d.situacao==='alarme'?'al':(d.situacao==='alerta'?'at':'');
 e.textContent={calibrando:`Calibrando: mantenha o ambiente normal por mais ${d.faltam*d.n} s.`,
  normal:'Sem sinais: ambiente sob controle.',alerta:`Sinal de alerta (regra ${d.ultima.regra}) na carta X-barra: o nível está mudando.`,
  alarme:d.ultima.regra==='R'?'Alarme: amplitude fora do limite na carta R (pico de ruído).':'Alarme: média fora dos limites na carta X-barra.'}[d.situacao];
 $('lx').textContent=cal?`Carta X-barra: LIC ${fx(L.lic)} · LC ${fx(L.lc)} · LSC ${fx(L.lsc)} dB`:'Carta X-barra: calibrando...';
 $('lr').textContent=cal?`Carta R: LC ${fx(L.rlc)} · LSC ${fx(L.rlsc)} dB`:'Carta R: calibrando...';
 grafico($('gx'),d.medias,cal?{lic:L.lic,lc:L.lc,lsc:L.lsc}:null,v=>cal&&(v>L.lsc||v<L.lic));
 grafico($('gr'),d.amplitudes,cal?{lic:0,lc:L.rlc,lsc:L.rlsc}:null,v=>cal&&v>L.rlsc);
 estado.silenciado=d.silenciado;$('bs').className=d.silenciado?'on':'';$('bs').textContent=d.silenciado?'Reativar alarmes':'Silenciar alarmes';
 $('acs').innerHTML=d.acoes.slice().reverse().map(a=>`<tr><td>${esc(a.hora)}</td><td>${esc(a.texto)}</td></tr>`).join('')||'<tr><td colspan="2" class="r">Nenhuma ação ainda.</td></tr>';
 $('rod').textContent=`Cardputer ${d.ip} · ligado há ${Math.floor(d.tempo/60)} min · ${d.recebidos} subgrupos · JSON em /dados`}
function atualizar(){fetch('dados').then(r=>r.json()).then(desenhar).catch(()=>{$('e').textContent='Sem resposta do Cardputer...';$('e').className='al'})}
function agir(p){if(!codigo){codigo=prompt('Código para agir na planta:')||'';if(!codigo)return}
 const c=new URLSearchParams(p);c.set('codigo',codigo);
 fetch('acao',{method:'POST',body:c}).then(r=>r.json().then(j=>{try{if(r.status==403){codigo='';sessionStorage.removeItem('codigo')}else sessionStorage.setItem('codigo',codigo)}catch(e){}
 $('msg').textContent=j.mensagem;atualizar()})).catch(()=>{$('msg').textContent='Sem resposta do Cardputer.'})}
atualizar();setInterval(atualizar,2000);
</script></body></html>)html";

void responder(int codigo, bool ok, const char* mensagem) {
  JsonDocument doc;
  doc["ok"] = ok;
  doc["mensagem"] = mensagem;
  String corpo;
  serializeJson(doc, corpo);
  servidor.send(codigo, "application/json", corpo);
}

void enviarDados() {
  JsonDocument doc;
  doc["leitura"] = isnan(ultimaLeitura) ? 0.0f : roundf(ultimaLeitura * 10.0f) / 10.0f;
  doc["lidas"] = lidas;
  doc["n"] = N;
  doc["fase"] = cep::nomeFase(monitor.fase);
  doc["faltam"] = monitor.faltamCalibrar();
  doc["situacao"] = situacao();
  doc["recebidos"] = monitor.recebidos;
  doc["alertas"] = monitor.alertas;
  doc["alarmes"] = monitor.alarmes;
  doc["silenciado"] = silenciado;
  doc["mensagem"] = (mensagemTela[0] && millis() < mensagemAte) ? mensagemTela : "";
  doc["ip"] = modoAP ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
  doc["tempo"] = millis() / 1000;
  JsonObject u = doc["ultima"].to<JsonObject>();
  u["numero"] = monitor.ultima.numero;
  u["media"] = monitor.ultima.media;
  u["amplitude"] = monitor.ultima.amplitude;
  u["acao"] = cep::nomeAcao(monitor.ultima.acao);
  char regra[2] = {monitor.ultima.regra, 0};
  u["regra"] = regra;
  JsonObject l = doc["limites"].to<JsonObject>();
  l["calibrado"] = monitor.fase == cep::ACOMPANHAMENTO;
  l["lic"] = monitor.lim.lic;
  l["lc"] = monitor.lim.lc;
  l["lsc"] = monitor.lim.lsc;
  l["rlc"] = monitor.lim.rlc;
  l["rlsc"] = monitor.lim.rlsc;
  l["retirados"] = monitor.lim.retirados;
  l["confiavel"] = monitor.lim.confiavel;
  float medias[cep::MonitorCEP::HIST], amplitudes[cep::MonitorCEP::HIST];
  int q = monitor.historico(medias, amplitudes, cep::MonitorCEP::HIST);
  JsonArray hm = doc["medias"].to<JsonArray>();
  JsonArray ha = doc["amplitudes"].to<JsonArray>();
  for (int i = 0; i < q; i++) {
    hm.add(roundf(medias[i] * 100.0f) / 100.0f);
    ha.add(roundf(amplitudes[i] * 100.0f) / 100.0f);
  }
  JsonArray la = doc["acoes"].to<JsonArray>();
  for (int i = 0; i < nAcoes; i++) {
    JsonObject a = la.add<JsonObject>();
    a["hora"] = acoes[i].hora;
    a["texto"] = acoes[i].texto;
  }
  String corpo;
  serializeJson(doc, corpo);
  servidor.send(200, "application/json", corpo);
}

void tratarAcao() {
  if (servidor.arg("codigo") != CODIGO_ACOES) {
    responder(403, false, "Código incorreto.");
    return;
  }
  String acao = servidor.arg("acao");
  if (acao == "aviso") {
    avisoPendente = true;
    registrarAcao("Aviso sonoro pedido pelo site");
    responder(200, true, "Aviso sonoro enviado: o Cardputer apita depois da leitura em andamento.");
  } else if (acao == "silenciar") {
    silenciado = servidor.arg("valor") == "1";
    registrarAcao(silenciado ? "Alarmes sonoros silenciados" : "Alarmes sonoros reativados");
    responder(200, true, silenciado ? "Alarmes silenciados: o alarme aparece só na tela e no site."
                                    : "Alarmes sonoros reativados.");
  } else if (acao == "mensagem") {
    char texto[31];                                  // até 30 caracteres: cabe numa linha da tela
    paraAscii(servidor.arg("texto"), texto, sizeof texto);
    if (!texto[0]) {
      responder(400, false, "Escreva uma mensagem.");
      return;
    }
    snprintf(mensagemTela, sizeof mensagemTela, "%s", texto);
    mensagemAte = millis() + MENSAGEM_MS;
    char registro[64];
    snprintf(registro, sizeof registro, "Mensagem na tela: %s", texto);
    registrarAcao(registro);
    responder(200, true, "Mensagem enviada para a tela do Cardputer (fica 30 s).");
  } else if (acao == "recalibrar") {
    monitor.recalibrar();
    lidas = 0;
    registrarAcao("Recalibração pedida pelo site");
    responder(200, true, "Recalibrando: mantenha o ambiente normal pelos próximos 100 s.");
  } else {
    responder(400, false, "Ação desconhecida. Use aviso, silenciar, mensagem ou recalibrar.");
  }
}

// ------------------------------------------------------------------------------------
// Rede e teclado
// ------------------------------------------------------------------------------------
void iniciarRede() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(REDE, SENHA);
  M5Cardputer.Display.drawString("Conectando ao WiFi...", 4, 112);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 20000) delay(250);
  if (WiFi.status() == WL_CONNECTED) {
    WiFi.setSleep(false);                            // sem economia de energia: o site responde mais rápido
    configTzTime("<-03>3", "pool.ntp.org", "time.google.com");    // hora de Brasília no registro
    Serial.printf("Conectado. Site: http://%s\n", WiFi.localIP().toString().c_str());
    Serial.printf("No celular (Termux): bash ferramentas/android/tunel.sh %s\n", WiFi.localIP().toString().c_str());
    return;
  }
  modoAP = true;                                     // sem rede: só para testes de bancada
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_NOME, AP_SENHA);
  Serial.printf("Sem WiFi: rede %s (senha %s), site em http://%s\n", AP_NOME, AP_SENHA,
                WiFi.softAPIP().toString().c_str());
}

void teclado() {
  if (!M5Cardputer.Keyboard.isChange()) return;
  if (M5Cardputer.Keyboard.isKeyPressed('s')) {
    silenciado = !silenciado;
    registrarAcao(silenciado ? "Alarmes silenciados pelo teclado" : "Alarmes reativados pelo teclado");
  }
  if (M5Cardputer.Keyboard.isKeyPressed('b')) avisoPendente = true;
  if (M5Cardputer.Keyboard.isKeyPressed('r')) {
    monitor.recalibrar();
    lidas = 0;
    registrarAcao("Recalibração pelo teclado");
  }
}

// ------------------------------------------------------------------------------------
void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  Serial.begin(115200);
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Display.setBrightness(120);
  M5Cardputer.Display.fillScreen(TFT_BLACK);
  M5Cardputer.Display.setFont(&fonts::Font0);
  M5.Led.setBrightness(40);

  cep::ConfiguracaoMonitor c;
  c.n = N;
  c.subgruposCalibracao = SUBGRUPOS_CALIBRACAO;
  monitor.reiniciar(c);

  iniciarRede();
  servidor.on("/", HTTP_GET, []() { servidor.send_P(200, "text/html; charset=utf-8", PAGINA); });
  servidor.on("/dados", HTTP_GET, enviarDados);
  servidor.on("/acao", HTTP_POST, tratarAcao);
  servidor.onNotFound([]() { servidor.send(404, "text/plain", "Use / ou /dados"); });
  servidor.begin();

  M5Cardputer.Speaker.end();                        // o microfone fica ligado; o alto-falante só no bipe
  M5Cardputer.Mic.begin();
  desenhar();
  atualizarLed();
}

void loop() {
  static unsigned long ultimaChecagem = 0;
  if (!modoAP && WiFi.status() != WL_CONNECTED && millis() - ultimaChecagem > 10000) {
    ultimaChecagem = millis();
    WiFi.reconnect();
  }

  float leitura = medirLeitura();                    // ~1 s, atendendo o site no meio
  if (isnan(leitura)) return;
  ultimaLeitura = leitura;
  subgrupo[lidas++] = leitura;
  if (lidas >= N) {
    lidas = 0;
    cep::Decisao d;
    monitor.receber(subgrupo, d);
    bool alarmeAgora = d.acao == cep::ALARME;
    if (alarmeAgora && !alarmeAnterior) {
      char registro[64];
      snprintf(registro, sizeof registro, "Alarme automático (%s) no subgrupo %d",
               d.regra == 'R' ? "carta R" : "carta X-barra", d.numero);
      registrarAcao(registro);
      if (!silenciado) bipe(3, 2500);
    }
    alarmeAnterior = alarmeAgora;
    Serial.printf("#%d %s %s média %.1f R %.1f\n", d.numero, cep::nomeFase(d.fase), cep::nomeAcao(d.acao),
                  d.media, d.amplitude);
  }
  if (avisoPendente) {
    avisoPendente = false;
    bipe(1, 1500);
  }
  desenhar();
  atualizarLed();
}

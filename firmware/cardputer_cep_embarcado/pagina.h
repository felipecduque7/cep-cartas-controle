// Página do site embarcado. Fica num .h porque o pré-processador do Arduino quebra
// strings brutas (R"...") dentro do .ino.
#pragma once
#include <Arduino.h>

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

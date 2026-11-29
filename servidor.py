#!/usr/bin/env python3
"""Servidor do CEP remoto em malha fechada (Projeto II: CEP completo num SBC, como o Raspberry Pi).

O ESP32 (ou o simulador) envia cada subgrupo medido por HTTP; o servidor roda o CEP do
pacote cep (calibração da X-barra e R, regras de alerta) e responde com o PWM que o
microcontrolador deve aplicar e com os comandos pedidos pelo site (ventoinha e parada).
Usa só a biblioteca padrão do Python, sem pacotes extras.

Uso:
    python servidor.py                         alvo 35 °C, especificação 32 a 38 °C, porta 8000
    python servidor.py --alvo 40 --lse 43 --lie 37 --porta 8080 --codigo 4321
    python servidor.py --modo ruido            Cardputer medindo o ruído ambiente (alarmes, sem PWM)

Rotas:
    GET  /           painel em tempo real: leitura, cartas X-barra e R, ações na planta
    GET  /estado     estado da malha em JSON
    POST /medicoes   {"subgrupo": [35.1, 35.0, 34.9, 35.2, 35.0], "pwm": 120}  -> decisão em JSON
    POST /acao       acao=ventoinha|parada|recalibrar, valor=1|0, codigo=...   -> ação na planta
                     (no modo ruido: acao=aviso|silenciar|pausa|recalibrar)
    GET  /relatorio  acrescenta o acompanhamento, os ajustes e as ações ao relatório PDF
"""

from __future__ import annotations

import argparse
import json
import signal
import socket
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, Dict, Optional
from urllib.parse import parse_qs

RAIZ = Path(__file__).resolve().parent
sys.path.insert(0, str(RAIZ))

from cep.malha import Configuracao, MalhaCEP, registrar_no_relatorio  # noqa: E402
from cep.processamento import Sessao  # noqa: E402
from cep.util import fmt  # noqa: E402

TAMANHO_MAXIMO = 64 * 1024
PAINEL = (RAIZ / "cep" / "painel.html").read_text(encoding="utf-8")


class Manipulador(BaseHTTPRequestHandler):
    server: "ServidorCEP"
    protocol_version = "HTTP/1.1"

    # --- respostas ----------------------------------------------------------------
    def _enviar(self, codigo: int, corpo: bytes, tipo: str) -> None:
        self.send_response(codigo)
        self.send_header("Content-Type", tipo)
        self.send_header("Content-Length", str(len(corpo)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(corpo)

    def _json(self, codigo: int, dados: Dict[str, Any]) -> None:
        self._enviar(codigo, json.dumps(dados, ensure_ascii=False).encode("utf-8"),
                     "application/json; charset=utf-8")

    def log_message(self, formato: str, *args) -> None:      # o servidor já imprime cada decisão
        if self.server.verboso:
            super().log_message(formato, *args)

    def _corpo(self) -> Dict[str, Any]:
        """Lê o corpo como JSON ou como formulário (a página envia formulário)."""
        try:
            tamanho = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            tamanho = -1
        if not 0 < tamanho <= TAMANHO_MAXIMO:
            raise ValueError("Corpo vazio ou grande demais.")
        texto = self.rfile.read(tamanho).decode("utf-8")
        if "json" in self.headers.get("Content-Type", "") or texto.lstrip().startswith("{"):
            dados = json.loads(texto)
            if not isinstance(dados, dict):
                raise ValueError("O corpo precisa ser um objeto JSON.")
            return dados
        return {chave: valores[-1] for chave, valores in parse_qs(texto).items()}

    # --- rotas ---------------------------------------------------------------------
    def do_GET(self) -> None:
        rota = self.path.split("?")[0].rstrip("/") or "/"
        if rota == "/estado":
            self._json(200, self.server.malha.estado())
        elif rota == "/relatorio":
            pdf = self.server.gerar_relatorio()
            self._json(200, {"pdf": pdf})
        elif rota == "/":
            self._enviar(200, PAINEL.encode("utf-8"), "text/html; charset=utf-8")
        else:
            self._json(404, {"erro": f"Rota {rota} não existe. Use /, /estado, /relatorio, POST /medicoes "
                                     "ou POST /acao."})

    def do_POST(self) -> None:
        rota = self.path.split("?")[0].rstrip("/")
        if rota == "/medicoes":
            self._medicoes()
        elif rota == "/acao":
            self._acao()
        else:
            self._json(404, {"erro": "Use POST /medicoes (ESP32) ou POST /acao (site)."})

    def _medicoes(self) -> None:
        try:
            dados = self._corpo()
            subgrupo = dados.get("subgrupo", dados.get("Data"))
            if not isinstance(subgrupo, list):
                raise ValueError('Campo "subgrupo" ausente: envie {"subgrupo": [medições], "pwm": valor}.')
            decisao = self.server.malha.receber(subgrupo, dados.get("pwm"))
        except (ValueError, UnicodeDecodeError) as erro:
            self._json(400, {"erro": str(erro)})
            return
        except Exception as erro:  # o servidor não pode cair no meio da demonstração
            self._json(500, {"erro": f"Falha ao processar o subgrupo: {erro}"})
            return
        self.server.mostrar(decisao)
        self._json(200, self.server.malha.resposta(decisao))

    def _acao(self) -> None:
        try:
            dados = self._corpo()
        except (ValueError, UnicodeDecodeError) as erro:
            self._json(400, {"ok": False, "mensagem": str(erro)})
            return
        if str(dados.get("codigo", "")) != self.server.codigo:
            self._json(403, {"ok": False, "mensagem": "Código incorreto."})
            return
        valor = dados.get("valor")
        if valor is not None:
            valor = str(valor).lower() in ("1", "true", "sim", "on")
        try:
            mensagem = self.server.malha.acionar(str(dados.get("acao", "")), valor)
        except ValueError as erro:
            self._json(400, {"ok": False, "mensagem": str(erro)})
            return
        if not self.server.silencioso:
            print(f">> Ação pelo site: {mensagem}", flush=True)
        self._json(200, {"ok": True, "mensagem": mensagem})


class ServidorCEP(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, endereco, malha: MalhaCEP, sessao: Sessao, verboso: bool = False, codigo: str = "2026"):
        super().__init__(endereco, Manipulador)
        self.malha = malha
        self.sessao = sessao
        self.verboso = verboso
        self.codigo = str(codigo)
        self.silencioso = False

    def mostrar(self, d) -> None:
        if self.silencioso:
            return
        marca = "!!" if d.alarme else "  "
        print(f"{marca} #{d.numero:<4} {d.fase:<14} média {fmt(d.media, 2):>7}  PWM {d.pwm:>3}  {d.acao:<9} "
              f"{d.motivo}", flush=True)

    def gerar_relatorio(self) -> Optional[str]:
        # O relatório sai de uma cópia: enquanto os gráficos e o PDF são gerados, o servidor
        # continua respondendo ao microcontrolador normalmente.
        copia = self.malha.copia_para_relatorio()
        with self.malha.trava_relatorio:
            return registrar_no_relatorio(copia, self.sessao)


def criar_servidor(host: str, porta: int, config: Configuracao, pasta_saida, verboso: bool = False,
                   silencioso: bool = True, codigo: str = "2026") -> ServidorCEP:
    sessao = Sessao(Path(pasta_saida))
    servidor = ServidorCEP((host, porta), MalhaCEP(config, sessao=sessao), sessao, verboso, codigo)
    servidor.silencioso = silencioso
    return servidor


# ----------------------------------------------------------------------
def ip_local() -> str:
    """IP desta máquina na rede local, para configurar o ESP32 (não envia nada pela rede)."""
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("10.255.255.255", 1))
            return s.getsockname()[0]
    except OSError:
        return "127.0.0.1"


def _parar(_sinal, _quadro):
    raise KeyboardInterrupt      # "systemctl stop" também gera o relatório antes de sair


def main(argv=None) -> int:
    for fluxo in (sys.stdout, sys.stderr):
        try:
            fluxo.reconfigure(errors="replace")
        except Exception:
            pass
    padrao = Configuracao()
    p = argparse.ArgumentParser(description="Servidor do CEP remoto (ESP32 + estufa, ou Cardputer + ruído).")
    p.add_argument("--modo", choices=["estufa", "ruido"], default="estufa",
                   help="estufa: temperatura com controle do PWM; ruido: ruído ambiente do Cardputer, com alarmes")
    p.add_argument("--host", default="0.0.0.0", help="endereço de escuta (padrão: todas as interfaces)")
    p.add_argument("--porta", type=int, default=8000)
    p.add_argument("--alvo", type=float, default=padrao.alvo, help="temperatura desejada")
    p.add_argument("--lse", type=float, default=None, help="padrão: 38 na estufa; nenhum no ruído")
    p.add_argument("--lie", type=float, default=None, help="padrão: 32 na estufa; nenhum no ruído")
    p.add_argument("--n", type=int, default=padrao.n, help="medições por subgrupo (igual ao firmware)")
    p.add_argument("--calibracao", type=int, default=padrao.subgrupos_calibracao,
                   help="subgrupos usados na calibração")
    p.add_argument("--ganho", type=float, default=padrao.ganho, help="PWM por grau de desvio no ajuste")
    p.add_argument("--espera", type=int, default=padrao.espera_apos_ajuste,
                   help="subgrupos de espera depois de cada ajuste")
    p.add_argument("--pwm-inicial", type=int, default=padrao.pwm_inicial)
    p.add_argument("--unidade", default=None, help="padrão: °C na estufa, dB no ruído")
    p.add_argument("--codigo", default="2026", help="código pedido pelo site antes das ações na planta")
    p.add_argument("--saida", default="saida_malha", help="pasta do relatório e das calibrações")
    p.add_argument("--verboso", action="store_true", help="mostra também cada requisição HTTP")
    a = p.parse_args(argv)
    if a.modo == "ruido":
        config = Configuracao.ruido(lse=a.lse, lie=a.lie, n=a.n, subgrupos_calibracao=a.calibracao,
                                    unidade=a.unidade or "dB")
    else:
        lse = padrao.lse if a.lse is None else a.lse
        lie = padrao.lie if a.lie is None else a.lie
        if not lie < a.alvo < lse:
            p.error("o alvo precisa ficar entre o LIE e o LSE")
        config = Configuracao(alvo=a.alvo, lse=lse, lie=lie, n=a.n, subgrupos_calibracao=a.calibracao,
                              ganho=a.ganho, espera_apos_ajuste=a.espera, pwm_inicial=a.pwm_inicial,
                              unidade=a.unidade or padrao.unidade)
    try:
        servidor = criar_servidor(a.host, a.porta, config, a.saida, verboso=a.verboso, silencioso=False,
                                  codigo=a.codigo)
    except OSError as erro:
        print(f"Não foi possível abrir a porta {a.porta}: {erro}. Tente outra com --porta.")
        return 1
    try:
        signal.signal(signal.SIGTERM, _parar)
    except (AttributeError, ValueError):
        pass
    ip = ip_local()
    print("Servidor do CEP remoto em execução.", flush=True)
    print(f"  Painel:               http://{ip}:{a.porta}/   (ou http://localhost:{a.porta}/)")
    if config.modo == "monitoramento":
        print(f"  No Cardputer:         deixe SERVIDOR vazio se este aparelho for o roteador; senão, "
              f"SERVIDOR = \"http://{ip}:{a.porta}/medicoes\"")
    else:
        print(f"  No firmware do ESP32: SERVIDOR = \"http://{ip}:{a.porta}/medicoes\"")
    print(f"  Acesso remoto:        cloudflared tunnel --url http://localhost:{a.porta}")
    c = config
    if c.modo == "monitoramento":
        print(f"  Monitoramento: {c.rotulo} em {c.unidade}, subgrupos de {c.n}, calibração com "
              f"{c.subgrupos_calibracao} subgrupos. Ctrl+C encerra e gera o relatório PDF.\n", flush=True)
    else:
        print(f"  Alvo {fmt(c.alvo, 1)} {c.unidade}, especificação {fmt(c.lie, 1)} a {fmt(c.lse, 1)} {c.unidade}, "
              f"subgrupos de {c.n}. Ctrl+C encerra e gera o relatório PDF.\n", flush=True)
    try:
        servidor.serve_forever()
    except KeyboardInterrupt:
        print("\nEncerrando...")
    finally:
        servidor.server_close()
        pdf = servidor.gerar_relatorio()
        if pdf:
            print(f"Relatório: {pdf}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())

"""A lógica do firmware (firmware/esp32_cep_embarcado/cep_embarcado.h) calcula o mesmo que o software do PC.

Compila o teste em C++ com o g++ do computador; sem compilador, os testes são pulados.
"""

import json
import os
import random
import shutil
import subprocess

import pytest

from cep.analise import calibrar
from cep.leitura import plano_de_dicionario

from conftest import RAIZ, SIMULADO

FONTE = RAIZ / "firmware" / "testes" / "teste_cep.cpp"


@pytest.fixture(scope="module")
def executavel(tmp_path_factory):
    compilador = shutil.which("g++")
    if not compilador:
        pytest.skip("g++ não encontrado")
    saida = tmp_path_factory.mktemp("firmware") / ("teste_cep.exe" if os.name == "nt" else "teste_cep")
    subprocess.run([compilador, "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(saida), str(FONTE)],
                   check=True, capture_output=True, text=True)
    return str(saida)


def rodar(executavel, entrada):
    return subprocess.run([executavel], input=entrada, capture_output=True, text=True, check=True).stdout


def comparar(executavel, subgrupos):
    n = len(subgrupos[0])
    entrada = f"cal {n} {len(subgrupos)}\n" + "\n".join(" ".join(map(str, s)) for s in subgrupos)
    lic, lc, lsc, rlc, rlsc, retirados, confiavel = rodar(executavel, entrada).split()
    r = calibrar(plano_de_dicionario({"Type": "X", "Goal": "Calibrar", "Data": subgrupos}))
    x, rr = r.series_finais
    assert float(lc) == pytest.approx(x.lc[0], abs=1e-4)
    assert float(lsc) == pytest.approx(x.lsc[0], abs=1e-4)
    assert float(lic) == pytest.approx(x.lic[0], abs=1e-4)
    assert float(rlc) == pytest.approx(rr.lc[0], abs=1e-4)
    assert float(rlsc) == pytest.approx(rr.lsc[0], abs=1e-4)
    assert int(retirados) == len(r.removidos)


def test_calibracao_igual_ao_pc_no_simulado(executavel):
    dados = json.loads(SIMULADO.read_text(encoding="utf-8"))["Data"]
    comparar(executavel, dados)


@pytest.mark.parametrize("semente", range(8))
def test_calibracao_igual_ao_pc_em_dados_aleatorios(executavel, semente):
    gerador = random.Random(semente)
    n = gerador.choice([3, 4, 5, 6, 8])
    subgrupos = [[round(gerador.gauss(35, 0.2), 2) for _ in range(n)] for _ in range(gerador.randint(15, 30))]
    for _ in range(gerador.randint(0, 3)):                 # alguns subgrupos com causa especial
        subgrupos[gerador.randrange(len(subgrupos))] = [round(gerador.gauss(36.5, 0.2), 2) for _ in range(n)]
    comparar(executavel, subgrupos)


def test_malha_embarcada_compensa_a_perturbacao(executavel):
    fim = rodar(executavel, "sim 180 100 4").strip().splitlines()[-1]
    campos = dict(item.split("=") for item in fim.split()[1:])
    assert campos["fase"] == "acompanhamento"
    assert abs(float(campos["lc"]) - 35) < 0.4
    assert int(campos["pwm"]) > int(campos["pwm_antes"]) + 30          # compensou o ambiente mais frio
    assert abs(float(campos["media_final"]) - float(campos["lc"])) < 0.4


# ---------------------------------------------------------------------------
# MonitorCEP (Cardputer, ruído ambiente) contra o servidor.py --modo ruido
# ---------------------------------------------------------------------------
def _sala_com_eventos(semente, total=140):
    """Ruído de uma sala com conversa, palmas, aumento gradual e uma recalibração no meio."""
    from cep.simulacao import AmbienteRuido
    gerador = random.Random(semente)
    sala = AmbienteRuido(semente=semente)
    subgrupos, recalibrar_em = [], gerador.randint(80, 100)
    for k in range(1, total + 1):
        if k == gerador.randint(30, 40):
            sala.nivel += gerador.choice([4.0, 8.0])                 # começa uma conversa
        if k == 60:
            sala.nivel = 45.0                                        # a conversa acaba
        if 65 <= k < 72:
            sala.nivel += 0.6                                        # barulho aumentando aos poucos
        sub = sala.subgrupo()
        if gerador.random() < 0.06:
            sub[gerador.randrange(5)] += gerador.choice([10.0, 15.0])   # palma: um pico em uma leitura
        subgrupos.append([round(v, 1) for v in sub])
    return subgrupos, recalibrar_em


def _comparar_monitor(executavel, subgrupos, recalibrar_em):
    from cep.malha import Configuracao, MalhaCEP
    malha = MalhaCEP(Configuracao.ruido())
    esperado = []
    for k, sub in enumerate(subgrupos, start=1):
        if k == recalibrar_em:
            malha.acionar("recalibrar")
        d = malha.receber(sub)
        esperado.append((d.numero, d.fase, d.acao))
    linhas = [("R " if k == recalibrar_em else "") + " ".join(map(str, sub))
              for k, sub in enumerate(subgrupos, start=1)]
    saida = rodar(executavel, f"mon 5 {len(subgrupos)}\n" + "\n".join(linhas)).strip().splitlines()
    obtido = [(int(c[0]), c[1], c[2]) for c in (linha.split() for linha in saida[:-1])]
    assert obtido == esperado
    lic, lc, lsc, rlc, rlsc = map(float, saida[-1].split()[1:6])
    lim = malha.limites()           # limites da última calibração (depois da recalibração)
    assert (lic, lc, lsc, rlc, rlsc) == pytest.approx(
        (lim["lic"], lim["lc"], lim["lsc"], lim["r_lc"], lim["r_lsc"]), abs=1e-3)
    return [acao for _, fase, acao in esperado if fase == "acompanhamento"]


@pytest.mark.parametrize("semente", range(8))
def test_monitor_embarcado_classifica_igual_ao_servidor(executavel, semente):
    subgrupos, recalibrar_em = _sala_com_eventos(semente)
    acoes = _comparar_monitor(executavel, subgrupos, recalibrar_em)
    assert "alarme" in acoes                       # o cenário exercita alarmes de verdade


def test_monitor_embarcado_exercita_todas_as_classes(executavel):
    acoes = []
    for semente in range(8):
        subgrupos, recalibrar_em = _sala_com_eventos(semente)
        acoes += _comparar_monitor(executavel, subgrupos, recalibrar_em)
    assert {"manter", "alerta", "alarme"} <= set(acoes)


def test_copias_do_cep_embarcado_sao_identicas():
    """O Arduino só compila arquivos da pasta do sketch: cada firmware tem a sua cópia do .h."""
    copias = sorted((RAIZ / "firmware").glob("*/cep_embarcado.h"))
    assert len(copias) >= 2
    referencia = copias[0].read_bytes()
    for copia in copias[1:]:
        assert copia.read_bytes() == referencia, f"{copia} diferente de {copias[0]}"


@pytest.mark.parametrize("sketch", ["cardputer_cep_embarcado", "esp32_cep_embarcado"])
def test_javascript_das_paginas_embarcadas_e_valido(sketch, tmp_path):
    """O site embarcado fica num texto dentro do sketch (.ino ou pagina.h); um erro de JavaScript só apareceria na placa."""
    import re
    node = shutil.which("node")
    if not node:
        pytest.skip("node não encontrado")
    pasta = RAIZ / "firmware" / sketch
    fonte = "".join(f.read_text(encoding="utf-8") for f in sorted(pasta.glob("*.*")) if f.suffix in (".ino", ".h"))
    pagina = re.search(r'R"html\((.*)\)html"', fonte, re.S).group(1)
    script = re.search(r"<script>(.*)</script>", pagina, re.S).group(1)
    arquivo = tmp_path / "pagina.js"
    arquivo.write_text(script, encoding="utf-8")
    subprocess.run([node, "--check", str(arquivo)], check=True, capture_output=True, text=True)

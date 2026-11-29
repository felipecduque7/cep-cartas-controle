"""Malha fechada: controlador CEP, estufa simulada, servidor HTTP e simulador do ESP32."""

import json
import threading
import urllib.error
import urllib.request

import pytest

from cep.malha import ACOMPANHAMENTO, CALIBRACAO, Configuracao, MalhaCEP
from cep.processamento import Sessao
from cep.simulacao import Estufa


def rodar(malha, estufa, subgrupos, perturbacao=None):
    for k in range(1, subgrupos + 1):
        if perturbacao and k == perturbacao[0]:
            estufa.ambiente = perturbacao[1]
        malha.receber(estufa.subgrupo(malha.pwm, malha.config.n))


def calibrada(semente=3):
    malha, estufa = MalhaCEP(), Estufa(semente=semente)
    rodar(malha, estufa, 60)
    assert malha.fase == ACOMPANHAMENTO
    return malha, estufa


def test_aquece_calibra_e_acompanha():
    malha, _ = calibrada()
    lim = malha.limites()
    assert lim["lic"] < lim["lc"] < lim["lsc"]
    assert abs(lim["lc"] - malha.config.alvo) < 0.3          # calibrou perto do alvo
    fases = [d.fase for d in malha.historico]
    assert fases.index(CALIBRACAO) < fases.index(ACOMPANHAMENTO)
    # durante a calibração o PWM fica fixo
    pwms = {d.pwm for d in malha.historico if d.fase == CALIBRACAO}
    assert len(pwms) == 1


def test_perturbacao_e_corrigida_pelo_sinal_da_carta():
    malha, estufa = calibrada()
    pwm_antes = malha.pwm
    rodar(malha, estufa, 100, perturbacao=(1, estufa.ambiente - 4.0))   # ambiente esfria 4 °C
    ajustes = [d for d in malha.historico if d.fase == ACOMPANHAMENTO and d.acao == "aumentar"]
    assert ajustes and "carta X-barra" in ajustes[0].motivo
    assert malha.pwm > pwm_antes + 30                         # compensou o ambiente mais frio
    finais = [d.media for d in malha.historico[-15:]]
    assert abs(sum(finais) / len(finais) - malha.limites()["lc"]) < 0.4


def test_sem_sinal_nao_mexe_no_processo():
    malha, estufa = calibrada()
    inicio = len(malha.historico)
    rodar(malha, estufa, 15)
    for d in malha.historico[inicio:]:
        if d.acao == "manter":
            assert d.pwm == malha.historico[inicio - 1].pwm or "Aguardando" in d.motivo


def test_acima_do_lse_desliga_o_aquecedor():
    malha, _ = calibrada()
    d = malha.receber([38.6, 38.7, 38.5, 38.8, 38.6])
    assert d.acao == "desligar" and d.pwm == 0 and d.alarme


def test_amplitude_anormal_pede_verificacao():
    malha, _ = calibrada()
    lc = malha.limites()["lc"]
    d = malha.receber([lc - 1.5, lc + 1.5, lc, lc, lc])
    assert d.acao == "verificar" and d.alarme and d.pwm == malha.historico[-2].pwm


def test_subgrupo_invalido():
    malha = MalhaCEP()
    with pytest.raises(ValueError, match="espera 5"):
        malha.receber([35.0, 35.1])
    with pytest.raises(ValueError, match="inválido"):
        malha.receber([35.0, 35.1, float("nan"), 35.0, 35.0])
    with pytest.raises(ValueError, match="números"):
        malha.receber([35.0, "abc", 35.0, 35.0, 35.0])


def test_calibracao_entra_no_relatorio_so_quando_ele_e_gerado(saida):
    from cep.malha import registrar_no_relatorio

    class SessaoQueNaoPodeSerUsada:
        def processar_plano(self, *_a, **_k):
            raise AssertionError("o recebimento dos subgrupos não pode gerar gráficos nem PDF")

    malha, estufa = MalhaCEP(Configuracao(), sessao=SessaoQueNaoPodeSerUsada()), Estufa(semente=5)
    rodar(malha, estufa, 70)                      # aquece, calibra e acompanha sem tocar no relatório
    assert malha.fase == ACOMPANHAMENTO

    sessao = Sessao(saida)
    malha.sessao = sessao
    registrar_no_relatorio(malha.copia_para_relatorio(), sessao)
    registrar_no_relatorio(malha.copia_para_relatorio(), sessao)     # gerar de novo não repete a calibração
    registro = json.loads(sessao.relatorio.caminho_registro.read_text(encoding="utf-8"))
    titulos = [b["titulo"] for b in registro["blocos"] if b["tipo"] == "secao"]
    assert sum(t.startswith("Calibração") for t in titulos) == 1
    assert sum(t.startswith("Acompanhamento") for t in titulos) == 2
    assert sum(t.startswith("Malha fechada") for t in titulos) == 2
    assert list((saida / "calibracoes").glob("*.json"))              # a calibração foi salva em disco
    # o acompanhamento do relatório usa exatamente os limites da calibração da malha
    plano = malha._plano(malha.subgrupos_acompanhamento(), "Acompanhar", com_limites=True)
    r = Sessao(saida).processar_plano(plano, avisar=lambda _t: None)
    assert r.origem_limites == "limites informados no próprio arquivo JSON"
    lim = malha.limites()
    x, rr = r.series_finais
    assert (x.lic[0], x.lc[0], x.lsc[0]) == pytest.approx((lim["lic"], lim["lc"], lim["lsc"]))
    assert (rr.lc[0], rr.lsc[0]) == pytest.approx((lim["r_lc"], lim["r_lsc"]))


def test_relatorio_nao_trava_o_recebimento(saida):
    malha, estufa = calibrada()
    copia = malha.copia_para_relatorio()
    with malha.trava_relatorio:                   # relatório "demorando" em outra thread
        d = malha.receber(estufa.subgrupo(malha.pwm))
    assert d.numero == len(malha.subgrupos)
    assert len(copia.subgrupos) == len(malha.subgrupos) - 1        # a cópia não muda depois de feita


def test_servidor_e_simulador_de_ponta_a_ponta(saida):
    servidor_mod = pytest.importorskip("servidor")
    from ferramentas.simulador_esp32 import simular
    app = servidor_mod.criar_servidor("127.0.0.1", 0, Configuracao(), saida)
    porta = app.server_address[1]
    fio = threading.Thread(target=app.serve_forever, daemon=True)
    fio.start()
    try:
        url = f"http://127.0.0.1:{porta}"
        respostas = simular(url, subgrupos=70, perturbacao=55, intervalo=0, semente=3, mostrar=lambda _t: None)
        assert respostas[-1]["fase"] == ACOMPANHAMENTO and "lsc" in respostas[-1]
        estado = json.loads(urllib.request.urlopen(url + "/estado").read())
        assert estado["subgrupos_recebidos"] == 70
        pagina = urllib.request.urlopen(url + "/").read().decode("utf-8")
        assert "Ações na planta" in pagina and "Carta R" in pagina
        assert estado["fase"] == ACOMPANHAMENTO and estado["limites"]["r_lsc"] > 0
        # subgrupo com tamanho errado volta como erro 400, sem derrubar o servidor
        pedido = urllib.request.Request(url + "/medicoes", data=b'{"subgrupo": [1, 2]}',
                                        headers={"Content-Type": "application/json"})
        with pytest.raises(urllib.error.HTTPError) as erro:
            urllib.request.urlopen(pedido)
        assert erro.value.code == 400
        pdf = json.loads(urllib.request.urlopen(url + "/relatorio").read())["pdf"]
        assert pdf.endswith(".pdf")
    finally:
        app.shutdown()
        app.server_close()


# ---------------------------------------------------------------------------
# Ações na planta pelo site (Projeto II)
# ---------------------------------------------------------------------------
def test_ventoinha_vai_na_resposta_e_a_carta_compensa():
    malha, estufa = calibrada()
    pwm_antes = malha.pwm
    malha.acionar("ventoinha", True)
    d = malha.receber(estufa.subgrupo(malha.pwm))
    assert malha.resposta(d)["ventoinha"] is True
    estufa.ventoinha = True                      # o ESP32 liga a ventoinha ao ler a resposta
    rodar(malha, estufa, 80)
    assert any(x.acao == "aumentar" for x in malha.historico if x.fase == ACOMPANHAMENTO)
    assert malha.pwm > pwm_antes + 25            # o aquecedor compensou a ventoinha
    assert malha.acoes[0]["acao"] == "ventoinha"


def test_parada_desliga_sem_contaminar_a_carta_e_retoma_o_pwm():
    malha, estufa = calibrada()
    pwm_antes, n_antes = malha.pwm, len(malha.subgrupos)
    malha.acionar("parada", True)
    for _ in range(3):
        d = malha.receber(estufa.subgrupo(0), pwm_atual=0)
        assert d.pwm == 0 and d.alarme and malha.resposta(d)["parada"] is True
    assert len(malha.subgrupos) == n_antes       # os subgrupos da parada não entram na carta
    malha.acionar("parada", False)
    d = malha.receber(estufa.subgrupo(0), pwm_atual=0)   # o ESP32 ainda informa o PWM 0 da parada
    assert d.pwm >= pwm_antes                    # voltou ao PWM de antes (ou mais, para compensar)


def test_recalibrar_volta_a_fase_de_calibracao():
    malha, estufa = calibrada()
    malha.acionar("recalibrar")
    assert malha.fase == CALIBRACAO and malha.limites() is None
    rodar(malha, estufa, malha.config.subgrupos_calibracao)
    assert malha.fase == ACOMPANHAMENTO and malha.limites() is not None


def test_acao_desconhecida():
    with pytest.raises(ValueError, match="desconhecida"):
        MalhaCEP().acionar("explodir")


def test_rota_de_acoes_exige_codigo(saida):
    servidor_mod = pytest.importorskip("servidor")
    app = servidor_mod.criar_servidor("127.0.0.1", 0, Configuracao(), saida, codigo="4321")
    threading.Thread(target=app.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{app.server_address[1]}/acao"

    def postar(corpo):
        pedido = urllib.request.Request(url, data=corpo.encode("utf-8"))
        try:
            with urllib.request.urlopen(pedido) as r:
                return r.status, json.loads(r.read())
        except urllib.error.HTTPError as erro:
            return erro.code, json.loads(erro.read())
    try:
        assert postar("acao=ventoinha&valor=1&codigo=0000")[0] == 403
        assert app.malha.ventoinha is False
        status, resposta = postar("acao=ventoinha&valor=1&codigo=4321")
        assert status == 200 and resposta["ok"] and app.malha.ventoinha is True
        assert postar('{"acao": "parada", "valor": true, "codigo": "4321"}')[0] == 200
        assert app.malha.parada is True
        assert postar("acao=explodir&codigo=4321")[0] == 400
    finally:
        app.shutdown()
        app.server_close()


# ---------------------------------------------------------------------------
# Modo monitoramento: ruído ambiente medido pelo Cardputer
# ---------------------------------------------------------------------------
def test_monitoramento_calibra_desde_o_inicio_e_alarma_na_conversa():
    from cep.simulacao import AmbienteRuido
    malha, sala = MalhaCEP(Configuracao.ruido()), AmbienteRuido(semente=4)
    assert malha.fase == CALIBRACAO
    for _ in range(malha.config.subgrupos_calibracao):
        malha.receber(sala.subgrupo())
    assert malha.fase == ACOMPANHAMENTO and malha.limites()["lc"] == pytest.approx(45, abs=1.5)
    tranquilos = [malha.receber(sala.subgrupo()) for _ in range(20)]
    assert sum(d.alarme for d in tranquilos) <= 1                 # sala normal: no máximo um alarme falso
    sala.nivel += 8                                               # começou uma conversa
    conversa = [malha.receber(sala.subgrupo()) for _ in range(5)]
    assert any(d.acao == "alarme" and d.alarme for d in conversa)
    assert all(d.pwm == 0 for d in conversa)                      # monitoramento não mexe em PWM


def test_monitoramento_aviso_e_uma_vez_e_pausa_nao_entra_na_carta():
    from cep.simulacao import AmbienteRuido
    malha, sala = MalhaCEP(Configuracao.ruido()), AmbienteRuido(semente=4)
    malha.acionar("aviso")
    assert malha.resposta(malha.receber(sala.subgrupo()))["aviso"] is True
    assert malha.resposta(malha.receber(sala.subgrupo()))["aviso"] is False
    malha.acionar("silenciar", True)
    assert malha.resposta(malha.receber(sala.subgrupo()))["silenciado"] is True
    n = len(malha.subgrupos)
    malha.acionar("pausa", True)
    d = malha.receber(sala.subgrupo())
    assert d.acao == "pausa" and len(malha.subgrupos) == n and malha.resposta(d)["pausa"] is True
    with pytest.raises(ValueError, match="aviso, silenciar, pausa"):
        malha.acionar("ventoinha", True)


def test_servidor_em_modo_ruido_com_simulador(saida):
    servidor_mod = pytest.importorskip("servidor")
    from ferramentas.simulador_esp32 import simular
    app = servidor_mod.criar_servidor("127.0.0.1", 0, Configuracao.ruido(), saida)
    threading.Thread(target=app.serve_forever, daemon=True).start()
    try:
        url = f"http://127.0.0.1:{app.server_address[1]}"
        respostas = simular(url, subgrupos=45, perturbacao=35, intervalo=0, semente=4, mostrar=lambda _t: None,
                            modo="ruido")
        assert any(r["alarme"] for r in respostas[35:])
        estado = json.loads(urllib.request.urlopen(url + "/estado").read())
        assert estado["modo"] == "monitoramento" and estado["unidade"] == "dB"
        pdf = json.loads(urllib.request.urlopen(url + "/relatorio").read())["pdf"]
        assert pdf.endswith(".pdf")
    finally:
        app.shutdown()
        app.server_close()


def test_javascript_do_painel_e_valido(tmp_path):
    import re
    import shutil
    import subprocess
    from conftest import RAIZ
    node = shutil.which("node")
    if not node:
        pytest.skip("node não encontrado")
    script = re.search(r"<script>(.*)</script>", (RAIZ / "cep" / "painel.html").read_text(encoding="utf-8"),
                       re.S).group(1)
    arquivo = tmp_path / "painel.js"
    arquivo.write_text(script, encoding="utf-8")
    subprocess.run([node, "--check", str(arquivo)], check=True, capture_output=True, text=True)

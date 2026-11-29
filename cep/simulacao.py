"""Modelo simples de uma estufa aquecida por PWM, para testar a malha fechada sem hardware.

Primeira ordem: a cada leitura, T ← T + (T_ambiente + K·PWM − T)·dt/τ, mais o ruído do sensor.
Com os valores padrão, PWM 255 leva a estufa a uns 20 °C acima do ambiente.
"""

from __future__ import annotations

import random
from dataclasses import dataclass, field
from typing import List, Optional


@dataclass
class Estufa:
    temperatura: float = 25.0       # °C no início
    ambiente: float = 25.0          # °C
    ganho: float = 0.08             # °C de equilíbrio por unidade de PWM
    tau: float = 30.0               # constante de tempo, em leituras
    ruido: float = 0.15             # desvio-padrão do sensor, em °C
    casas: int = 2                  # resolução do valor enviado
    semente: Optional[int] = None
    ventoinha: bool = False         # ligada, ela aumenta a perda de calor da estufa
    efeito_ventoinha: float = 4.0   # °C a menos no equilíbrio com a ventoinha ligada
    _aleatorio: random.Random = field(init=False, repr=False)

    def __post_init__(self) -> None:
        self._aleatorio = random.Random(self.semente)

    def ler(self, pwm: float) -> float:
        """Avança uma leitura com o PWM aplicado e devolve o valor medido pelo sensor."""
        alvo = self.ambiente + self.ganho * pwm - (self.efeito_ventoinha if self.ventoinha else 0.0)
        self.temperatura += (alvo - self.temperatura) / self.tau
        return round(self.temperatura + self._aleatorio.gauss(0.0, self.ruido), self.casas)

    def subgrupo(self, pwm: float, n: int = 5) -> List[float]:
        return [self.ler(pwm) for _ in range(n)]


@dataclass
class AmbienteRuido:
    """Nível de ruído de uma sala, como o Cardputer mede: cada leitura é o nível (dB) de 100 ms de som."""
    nivel: float = 45.0             # dB de fundo
    variacao: float = 1.5           # desvio-padrão entre leituras, em dB
    deriva: float = 0.3             # passeio lento do fundo entre subgrupos
    casas: int = 1
    semente: Optional[int] = None
    _aleatorio: random.Random = field(init=False, repr=False)

    def __post_init__(self) -> None:
        self._aleatorio = random.Random(self.semente)
        self._fundo = self.nivel

    def ler(self) -> float:
        return round(self._fundo + self._aleatorio.gauss(0.0, self.variacao), self.casas)

    def subgrupo(self, n: int = 5) -> List[float]:
        # o fundo oscila devagar em torno do nível (sala "normal")
        self._fundo += self._aleatorio.gauss(0.0, self.deriva) + 0.2 * (self.nivel - self._fundo)
        return [self.ler() for _ in range(n)]

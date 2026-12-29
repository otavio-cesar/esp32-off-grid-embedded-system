# Monitor de corrente e controle de relé com ESP32

Este projeto utiliza um ESP32 para medir a corrente por meio de um sinal
condicionado, estimar a potência da carga e controlar um relé com base em
limites de proteção.

## Medição do sinal

O sinal analógico condicionado é lido pelo GPIO 34 usando o ADC de 12 bits do
ESP32, com atenuação de 11 dB. O firmware coleta 400 amostras a 2 kHz para
calcular o valor RMS da tensão alternada após a remoção do bias DC.

A corrente é estimada a partir do valor de RMS pela equação:

```text
Corrente (A) = 9,295629481419246 * Vrms - 0,178376044032725
```

Valores negativos de corrente são corrigidos para zero antes de calcular a
potência estimada.

A potência é calculada considerando uma tensão residencial de 120 V:

```text
Potência (W) = Corrente (A) * 120 V
```

## Controle do relé e proteção

O relé é controlado pelo GPIO 26 e opera com lógica ativa em nível baixo. O
buzzer ativo está ligado ao GPIO 27.

A proteção funciona com duas faixas de potência:

- entre 500 W e 800 W, o relé é desligado se a condição permanecer por 2 segundos;
- acima de 800 W, o relé é desligado imediatamente;
- após um desligamento, o relé permanece desativado por 30 segundos;
- depois dos 30 segundos, o relé religa se a potência estiver abaixo de 500 W;
- o buzzer é acionado quando o relé é desligado por sobrecarga;
- a corrente medida no momento de cada desligamento é salva, mantendo os últimos 5 valores.

Ao inicializar, o programa mantém o relé desligado durante os primeiros 3
segundos. Depois desse período, o relé pode ser ligado se a potência estiver
abaixo de 500 W.

## Display

O display OLED SSD1306 de 128 x 64 pixels mostra:

- tensão RMS;
- corrente estimada;
- potência estimada.
- os últimos 5 valores de corrente que causaram desligamentos, do mais recente para o mais antigo.

## Ligações principais

| Componente | Pino do ESP32 | Função |
|---|---:|---|
| Sinal analógico condicionado | GPIO 34 | Entrada do ADC |
| Módulo relé | GPIO 26 | Saída digital ativa em nível baixo |
| Buzzer ativo | GPIO 27 | Alarme de desligamento |
| OLED SSD1306 | Barramento I2C | Exibição das medições |

## Bibliotecas

- Adafruit GFX Library
- Adafruit SSD1306
- Wire

## Compilação

O projeto é compatível com a placa genérica `esp32:esp32:esp32` do pacote ESP32
para Arduino.

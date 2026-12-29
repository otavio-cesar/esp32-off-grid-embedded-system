#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
#define OLED_RESET -1
#define SCREEN_ADDRESS 0x3C

Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

const int pinoADC = 34;
const unsigned long taxaAmostragemHz = 2000UL;
const unsigned long periodoAmostragemUs = 1000000UL / taxaAmostragemHz;
// 200 ms correspondem a 12 ciclos completos de uma rede de 60 Hz.
const int numeroAmostras = 400;
const int tensaoResidencia = 120;
const float coeficienteA = 9.295629481419246f;
const float coeficienteB = -0.178376044032725f;

#define BIAS_156 25
#define RELE1 26
#define BUZZER 27

const float limitePotencia = 500.0f;
const float limiteDesligamentoImediato = 800.0f;
const unsigned long tempoConfirmacaoSobrecarga = 6000UL;
const unsigned long tempoMinimoDesligado = 30000UL;
const unsigned long janelaTresDesligamentos = 180000UL;
const unsigned long tempoBloqueioDezMinutos = 600000UL;
const unsigned long tempoEsperaInicial = 3000UL;
const unsigned long duracaoBip = 500UL;
const int quantidadeHistorico = 5;
const int quantidadeDesligamentosJanela = 3;

bool releLigado = false;
bool releFoiDesligado = false;
bool esperaInicialConcluida = false;
bool buzzerLigado = false;
unsigned long momentoDesligamentoRele = 0;
unsigned long momentoInicioBloqueio = 0;
unsigned long inicioBip = 0;
unsigned long inicioSobrecarga = 0;
unsigned long inicioPotenciaBaixa = 0;
unsigned long momentosDesligamentos[quantidadeDesligamentosJanela] = {0};
float ultimasCorrentes[quantidadeHistorico] = {0.0f};
int quantidadeCorrentesSalvas = 0;
int quantidadeDesligamentosRecentes = 0;
bool bloqueioDezMinutosAtivo = false;

void setup() {
  // Produz 1,65 Volts
  dacWrite(BIAS_156, 128);
  
  pinMode(RELE1, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  // Mantem o rele desligado durante a inicializacao.
  digitalWrite(RELE1, HIGH);
  digitalWrite(BUZZER, LOW);

  iniciarBip();
  aguardarAtualizandoBuzzer(duracaoBip);

  Serial.begin(115200);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  if (!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
    Serial.println(F("Falha ao inicializar o display SSD1306."));
    for (;;) {
      delay(1000);
    }
  }

  // Gira a interface 90 graus no sentido horario (formato 64 x 128).
  display.setRotation(1);
  display.clearDisplay();
  display.display();
}

void loop() {
  float vrms = medirTensaoRms();

  float corrente = coeficienteA * vrms + coeficienteB;

  if (corrente < 0.0f) {
    corrente = 0.0f;
  }

  float potencia = corrente * tensaoResidencia;

  controlarRele(potencia, corrente);
  displayLED(vrms, corrente, potencia);
  verificarBuzzer(potencia);
  Serial.println("Enviando dados pela serial...");

  aguardarAtualizandoBuzzer(500UL);
}

float medirTensaoRms() {
  double mediaMv = 0.0;
  double somaDesviosQuadrados = 0.0;
  unsigned long proximaAmostra = micros();

  for (int i = 0; i < numeroAmostras; i++) {
    long tempoRestante = (long)(proximaAmostra - micros());
    if (tempoRestante > 0) {
      delayMicroseconds((unsigned int)tempoRestante);
    }
    proximaAmostra += periodoAmostragemUs;

    uint32_t amostraMv = analogReadMilliVolts(pinoADC);

    // Algoritmo de Welford: calcula o RMS da componente alternada usando
    // todas as amostras. A media representa o bias DC e e removida.
    double delta = (double)amostraMv - mediaMv;
    mediaMv += delta / (i + 1);
    double delta2 = (double)amostraMv - mediaMv;
    somaDesviosQuadrados += delta * delta2;
  }

  return sqrt(somaDesviosQuadrados / numeroAmostras) / 1000.0;
}

void controlarRele(float potencia, float corrente) {
  unsigned long agora = millis();

  if (releLigado) {
    bool deveDesligar = false;

    // Acima de 800 W, desliga imediatamente.
    if (potencia > limiteDesligamentoImediato) {
      deveDesligar = true;
    }
    // Entre 500 W e 800 W, exige 6 segundos contínuos.
    else if (potencia > limitePotencia) {
      if (inicioSobrecarga == 0) {
        inicioSobrecarga = agora;
      }
      else if (agora - inicioSobrecarga >= tempoConfirmacaoSobrecarga) {
        deveDesligar = true;
      }
    }
    else {
      inicioSobrecarga = 0;
    }

    // Enquanto o rele esta ligado, nao e necessario confirmar potencia baixa.
    inicioPotenciaBaixa = 0;

    if (deveDesligar) {
      releLigado = false;
      digitalWrite(RELE1, HIGH);

      momentoDesligamentoRele = agora;
      releFoiDesligado = true;
      inicioSobrecarga = 0;
      registrarDesligamento(corrente, agora);

      iniciarBip();
      Serial.println("Relé desativado por sobrecarga.");
    }

    return;
  }

  // Mantém o relé desligado durante os primeiros 3 segundos após a inicialização.
  if (!esperaInicialConcluida) {
    if (agora < tempoEsperaInicial) {
      return;
    }

    esperaInicialConcluida = true;
  }

  // Apos 3 desligamentos em menos de 180 segundos, mantem o rele
  // desativado por 10 minutos.
  if (bloqueioDezMinutosAtivo) {
    if (agora - momentoInicioBloqueio < tempoBloqueioDezMinutos) {
      return;
    }

    bloqueioDezMinutosAtivo = false;
    quantidadeDesligamentosRecentes = 0;
  }

  // Apos um desligamento, mantem o rele desativado por pelo menos 30 segundos.
  if (releFoiDesligado &&
      agora - momentoDesligamentoRele < tempoMinimoDesligado) {
    return;
  }

  // Abaixo de 500 W, a potencia precisa permanecer nessa condicao por 6 segundos
  // antes de religar o rele.
  if (potencia >= limitePotencia) {
    inicioPotenciaBaixa = 0;
    return;
  }

  if (inicioPotenciaBaixa == 0) {
    inicioPotenciaBaixa = agora;
    return;
  }

  if (agora - inicioPotenciaBaixa < tempoConfirmacaoSobrecarga) {
    return;
  }

  inicioPotenciaBaixa = 0;

  releLigado = true;
  digitalWrite(RELE1, LOW);

  Serial.println("Relé acionado.");
}

void registrarDesligamento(float corrente, unsigned long agora) {
  while (quantidadeDesligamentosRecentes > 0 &&
         agora - momentosDesligamentos[0] >= janelaTresDesligamentos) {
    for (int i = 1; i < quantidadeDesligamentosRecentes; i++) {
      momentosDesligamentos[i - 1] = momentosDesligamentos[i];
    }
    quantidadeDesligamentosRecentes--;
  }

  if (quantidadeDesligamentosRecentes < quantidadeDesligamentosJanela) {
    momentosDesligamentos[quantidadeDesligamentosRecentes] = agora;
    quantidadeDesligamentosRecentes++;
  }

  if (quantidadeDesligamentosRecentes >= quantidadeDesligamentosJanela) {
    bloqueioDezMinutosAtivo = true;
    momentoInicioBloqueio = agora;
    Serial.println("3 desligamentos em menos de 180 segundos. Relé bloqueado por 10 minutos.");
  }

  for (int i = quantidadeHistorico - 1; i > 0; i--) {
    ultimasCorrentes[i] = ultimasCorrentes[i - 1];
  }

  if (quantidadeCorrentesSalvas < quantidadeHistorico) {
    quantidadeCorrentesSalvas++;
  }

  ultimasCorrentes[0] = corrente;
}

void verificarBuzzer(float potencia) {
  (void)potencia;
  atualizarBuzzer();
}

void iniciarBip() {
  digitalWrite(BUZZER, HIGH);
  buzzerLigado = true;
  inicioBip = millis();
}

void atualizarBuzzer() {
  if (buzzerLigado && millis() - inicioBip >= duracaoBip) {
    digitalWrite(BUZZER, LOW);
    buzzerLigado = false;
  }
}

void aguardarAtualizandoBuzzer(unsigned long tempoEspera) {
  unsigned long inicioEspera = millis();

  while (millis() - inicioEspera < tempoEspera) {
    atualizarBuzzer();
    delay(1);
  }

  atualizarBuzzer();
}

void displayLED(float vrms, float corrente, float potencia) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("Vrms:");
  display.print(vrms, 2);
  display.print("V");

  display.setCursor(0, 12);
  display.print("Atual:");
  display.print(corrente, 2);
  display.print("A");

  display.setCursor(0, 24);
  display.print("Pot:");
  display.print(potencia, 0);
  display.print("W");

  display.setCursor(0, 38);
  display.print("Ultimas A:");

  for (int i = 0; i < quantidadeHistorico; i++) {
    display.setCursor(0, 48 + (i * 10));
    display.print(i + 1);
    display.print(": ");

    if (i < quantidadeCorrentesSalvas) {
      display.print(ultimasCorrentes[i], 2);
      display.print("A");
    }
    else {
      display.print("--");
    }
  }

  display.display();
}

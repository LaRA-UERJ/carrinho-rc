#include <WiFi.h>
#include <WebServer.h>
#include <esp_system.h>   // esp_reset_reason(): motivo do ultimo reinicio
#include "pagina.h"

// Controle Bluetooth direto no ESP32 (Bluepad32).
// Só existe quando o código é compilado com a placa "esp32_bluepad32"
// (pacote esp32-bluepad32 na Arduino IDE). Com a placa ESP32 comum, o código
// compila do mesmo jeito, só que sem o controle Bluetooth (fica só a página).
#if __has_include(<Bluepad32.h>)
#include <Bluepad32.h>
#define TEM_CONTROLE_BT 1
#else
#define TEM_CONTROLE_BT 0
#endif

// ==========================================
// 1. CONFIGURAÇÃO DA REDE WI-FI (Access Point)
// ==========================================
const char* ssid = "Astro_Rc";
const char* password = "dias1234";

// Inicia o servidor web na porta padrão HTTP (80)
WebServer server(80);

// ==========================================
// 2. CONFIGURAÇÃO DOS PINOS E MOTORES (UMA PONTE H)
// ==========================================
// Canal A (hoje move o lado direito: ver CORRIGIR_FRENTE_RE)
const int ENA = 13;
const int IN1 = 14;
const int IN2 = 27;

// Canal B (hoje move o lado esquerdo: ver CORRIGIR_FRENTE_RE)
const int IN3 = 26;
const int IN4 = 25;
const int ENB = 33;

// Canais de PWM (usados só pelo núcleo ESP32 2.x, que é o do Bluepad32)
const int CANAL_ENA = 0;
const int CANAL_ENB = 1;

// Pino da Buzina
const int BUZINA_PIN = 23;

// Pinos do Sensor Ultrassônico (HC-SR04)
// O alarme de ré foi retirado; os pinos continuam ligados e reservados
// para um uso futuro do sensor.
const int TRIG_PIN = 4;
const int ECHO_PIN = 35;

// ==========================================
// PARADA DE SEGURANÇA (failsafe)
// ==========================================
// Enquanto o carrinho anda pela página, ela repete o comando a cada 150ms.
// Se o ESP ficar TEMPO_LIMITE_MS sem receber a repetição (Wi-Fi caiu, celular
// travou, aba fechada...), ele para os motores / desliga a buzina sozinho.
// Pelo controle Bluetooth, quem faz esse papel é a desconexão do controle.
const unsigned long TEMPO_LIMITE_MS = 500;
bool motoresAtivos = false;
bool buzinaManual = false;
unsigned long ultimoComandoMotor = 0;
unsigned long ultimoComandoBuzina = 0;

// ==========================================
// PWM: o jeito de configurar mudou entre o núcleo ESP32 2.x e o 3.x
// ==========================================
#if ESP_ARDUINO_VERSION_MAJOR >= 3
void configurarPWM(int pino, int canal) { ledcAttach(pino, 1000, 10); }
void escreverPWM(int pino, int canal, int valor) { ledcWrite(pino, valor); }
#else
void configurarPWM(int pino, int canal) { ledcSetup(canal, 1000, 10); ledcAttachPin(pino, canal); }
void escreverPWM(int pino, int canal, int valor) { ledcWrite(canal, valor); }
#endif

// Declaração antecipada da função parar para o configurarPinos não dar erro
void parar();

void configurarPinos() {
    // Configura os pinos de direção como SAÍDA
    pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
    pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);

    // Configura buzina e garante que comece desligada
    pinMode(BUZINA_PIN, OUTPUT);
    digitalWrite(BUZINA_PIN, LOW);

    // Pinos do Sensor Ultrassônico (reservados): Trig fica em LOW, parado
    pinMode(TRIG_PIN, OUTPUT);
    digitalWrite(TRIG_PIN, LOW);
    pinMode(ECHO_PIN, INPUT);

    // Configura o PWM para o controle de velocidade (1000 Hz, 10 bits = 0 a 1023)
    configurarPWM(ENA, CANAL_ENA);
    configurarPWM(ENB, CANAL_ENB);

    parar(); // Garante que o robô inicie parado
}

// PWM mínimo que de fato faz a roda girar. Abaixo disso o motor DC só chia e
// esquenta sem sair do lugar, então o curso do analógico começa daqui.
// Se o carrinho não andar com o analógico pouco empurrado, aumente; se ele
// já sair rápido demais, diminua.
const int PWM_MINIMO = 400;

// Aciona UM lado da ponte H com velocidade proporcional.
// velocidade: -1023 (ré total) .. 0 (parado) .. 1023 (frente total)
void acionarLado(int pinoA, int pinoB, int pinoEN, int canal, int velocidade) {
    velocidade = constrain(velocidade, -1023, 1023);
    if (velocidade == 0) {
        digitalWrite(pinoA, LOW); digitalWrite(pinoB, LOW);
        escreverPWM(pinoEN, canal, 0);
        return;
    }
    digitalWrite(pinoA, velocidade > 0 ? HIGH : LOW);
    digitalWrite(pinoB, velocidade > 0 ? LOW : HIGH);
    escreverPWM(pinoEN, canal, map(abs(velocidade), 1, 1023, PWM_MINIMO, 1023));
}

// Comandos de Movimento
// Ajuste de fiação: no carrinho montado, os lados (virar) estavam certos, mas
// frente e ré saíam trocadas. Inverter só a polaridade dos motores trocaria
// também esquerda/direita, então a correção é trocar os canais E inverter os
// dois: o canal B leva o lado esquerdo e o canal A o direito, ambos com o
// sentido invertido (é como se a frente do chassi fosse o outro lado).
// Se um dia refizer a fiação e frente/ré voltarem a sair trocadas, mude para false.
const bool CORRIGIR_FRENTE_RE = true;

void moverMotores(int velEsquerda, int velDireita) {
    if (CORRIGIR_FRENTE_RE) {
        acionarLado(IN1, IN2, ENA, CANAL_ENA, -velDireita);
        acionarLado(IN3, IN4, ENB, CANAL_ENB, -velEsquerda);
    } else {
        acionarLado(IN1, IN2, ENA, CANAL_ENA, velEsquerda);
        acionarLado(IN3, IN4, ENB, CANAL_ENB, velDireita);
    }
}
void parar() { moverMotores(0, 0); }

// Chamado a cada comando de movimento: marca que os motores estão ligados
// e renova o prazo do failsafe
void manterMotores() {
    motoresAtivos = true;
    ultimoComandoMotor = millis();
}

// Declaração antecipada: o controle Bluetooth também é avisado quando algo manda parar
void travarControle();

void pararTudo() {
    parar();
    motoresAtivos = false;
    travarControle();
}

// ==========================================
// 3. CONTROLE BLUETOOTH DIRETO NO ESP32 (Bluepad32)
// ==========================================
// Funciona com controles Switch Pro (e GameSir no modo Switch), Xbox Wireless,
// PlayStation 4/5 e controles Bluetooth de Android. Os botões seguem a posição
// do controle de Xbox: "A" é o botão de baixo e "B" o da direita.
//
//   Analógico DIREITO: para onde o carrinho vai (frente, ré e lados), devagar
//   RT / ZR (gatilho direito): acelera, até a velocidade máxima
//   LT / ZL (gatilho esquerdo): freia (apertado até o fim = freio total)
//   Botão de baixo (A no Xbox, B no Switch): buzina
//   Botão da direita (B no Xbox, A no Switch): parada de emergência
//
// Mesmos ajustes da página (data/script.js), para o carrinho se comportar igual:
const float ZONA_MORTA_CONTROLE = 0.15;     // folga ("drift") do analógico
const float VELOCIDADE_SO_ANALOGICO = 0.35; // só com o analógico, anda a 35%; o RT leva até 100%
const float FREIO_TOTAL = 0.9;              // LT acima de 90%: freio total (trava as rodas)
const bool RE_COMO_CARRO = true;            // na ré, virar à direita leva a traseira para a direita

// Perda de sinal: controles como o Switch Pro (e o GameSir no modo Switch)
// mandam dados o tempo todo, mesmo parados. Se esses dados param de chegar
// por SINAL_PERDIDO_MS (saiu de alcance, bateria acabou, interferência), o
// carrinho para na hora, sem esperar o Bluetooth "desistir" da conexão,
// o que pode levar vários segundos.
const unsigned long SINAL_PERDIDO_MS = 300;

#if TEM_CONTROLE_BT
ControllerPtr controleBT = nullptr;
String modeloControle = "";
#endif
bool controleMovendo = false;   // o controle está mandando nos motores agora
bool controleTravado = false;   // depois de um "parar", espera o controle voltar ao centro
bool buzinaControle = false;
bool emergenciaControle = false;
bool freandoControle = false;

// Diagnóstico da conexão (aparece no monitor serial e em /diag)
unsigned long ultimoDadoControle = 0;
float intervaloMedioMs = 1000;      // média do tempo entre pacotes do controle
bool controleTransmiteSempre = false;
unsigned long pacotesNoPeriodo = 0;
unsigned long inicioPeriodo = 0;
float pacotesPorSegundo = 0;
unsigned long sinaisPerdidos = 0;
unsigned long desconexoes = 0;

void travarControle() {
    controleMovendo = false;
    freandoControle = false;
    controleTravado = true;
}

// Freio de verdade: as duas entradas da ponte H em HIGH curto-circuitam o
// motor, que para bem mais rápido do que só cortando a força
void frearMotores() {
    digitalWrite(IN1, HIGH); digitalWrite(IN2, HIGH);
    digitalWrite(IN3, HIGH); digitalWrite(IN4, HIGH);
    escreverPWM(ENA, CANAL_ENA, 1023);
    escreverPWM(ENB, CANAL_ENB, 1023);
}

#if TEM_CONTROLE_BT
void aoConectarControle(ControllerPtr c) {
    if (controleBT != nullptr) {   // só um controle por vez
        c->disconnect();
        return;
    }
    controleBT = c;
    modeloControle = c->getModelName();
    controleTravado = true;   // só começa a andar depois de soltar tudo
    ultimoDadoControle = millis();
    intervaloMedioMs = 1000;
    controleTransmiteSempre = false;
    // Com o controle conectado, o ESP para de procurar controles novos:
    // essa busca divide o rádio com o Wi-Fi e com o próprio controle e
    // deixa a conexão ruim.
    BP32.enableNewBluetoothConnections(false);
    Serial.printf("Controle conectado: %s\n", modeloControle.c_str());
    c->playDualRumble(0, 150, 0x80, 0x80);   // vibradinha de "conectou"
}

void aoDesconectarControle(ControllerPtr c) {
    if (c != controleBT) return;
    controleBT = nullptr;
    modeloControle = "";
    desconexoes++;
    Serial.println("Controle desconectado: carrinho parado.");
    if (controleMovendo || freandoControle) pararTudo();
    controleMovendo = false;
    freandoControle = false;
    if (buzinaControle && !buzinaManual) digitalWrite(BUZINA_PIN, LOW);
    buzinaControle = false;
    emergenciaControle = false;
    // Volta a aceitar controles (o mesmo reconecta sozinho, ou pareia outro)
    BP32.enableNewBluetoothConnections(true);
}

// Converte o eixo do Bluepad32 (-512..511) para -1..1, com zona morta
float lerEixo(int32_t bruto) {
    float v = constrain(bruto / 512.0f, -1.0f, 1.0f);
    if (fabsf(v) < ZONA_MORTA_CONTROLE) return 0;
    return (v > 0 ? 1 : -1) * (fabsf(v) - ZONA_MORTA_CONTROLE) / (1 - ZONA_MORTA_CONTROLE);
}

// Chamado a cada pacote novo do controle
void lerControleBT() {
    ControllerPtr c = controleBT;
    if (c == nullptr || !c->isConnected() || !c->isGamepad()) return;

    // Diagnóstico: de quanto em quanto tempo chegam os pacotes
    unsigned long agora = millis();
    intervaloMedioMs = intervaloMedioMs * 0.9f + (agora - ultimoDadoControle) * 0.1f;
    controleTransmiteSempre = intervaloMedioMs < 100;
    ultimoDadoControle = agora;
    pacotesNoPeriodo++;

    float y = -lerEixo(c->axisRY());   // analógico direito: + frente
    float x = lerEixo(c->axisRX());    //                    + direita
    float acelerador = constrain(c->throttle() / 1023.0f, 0.0f, 1.0f);   // RT
    float freio = constrain(c->brake() / 1023.0f, 0.0f, 1.0f);           // LT
    bool emergencia = c->b();
    bool buzina = c->a();

    // Parada de emergência: para tudo na hora que aperta
    if (emergencia && !emergenciaControle) pararTudo();
    emergenciaControle = emergencia;

    // Buzina enquanto segura o botão
    if (buzina != buzinaControle) digitalWrite(BUZINA_PIN, (buzina || buzinaManual) ? HIGH : LOW);
    buzinaControle = buzina;

    // Depois de um "parar" (emergência, botão da página, sinal perdido...),
    // só volta a andar quando o analógico e os gatilhos voltam ao centro
    if (controleTravado) {
        if (emergencia || y != 0 || x != 0 || acelerador > 0.05f || freio > 0.05f) return;
        controleTravado = false;
    }

    // LT até o fim: freio total, segura o carrinho parado
    if (freio >= FREIO_TOTAL) {
        frearMotores();
        freandoControle = true;
        controleMovendo = true;   // o controle está no comando (a página não interfere)
        return;
    }
    freandoControle = false;

    // Velocidade: só o analógico = devagar; RT soma até 100%; LT tira
    float escala = (VELOCIDADE_SO_ANALOGICO + (1 - VELOCIDADE_SO_ANALOGICO) * acelerador) * (1 - freio);

    // Mesma mistura da página: direção -> potência de cada lado
    if (RE_COMO_CARRO && y < 0) x = -x;
    float esq = y + x;
    float dir = y - x;
    float maior = max(1.0f, max(fabsf(esq), fabsf(dir)));
    int velEsq = round(esq / maior * escala * 1023);
    int velDir = round(dir / maior * escala * 1023);

    if (velEsq != 0 || velDir != 0) {
        moverMotores(velEsq, velDir);
        controleMovendo = true;
    } else if (controleMovendo) {
        parar();   // soltou tudo: para (sem travar, pode andar de novo direto)
        controleMovendo = false;
        motoresAtivos = false;
    }
}

// Chamado a todo loop: para o carrinho se o controle sumir sem desconectar
void vigiarSinalControle() {
    unsigned long agora = millis();
    if (controleBT != nullptr && controleTransmiteSempre &&
        (controleMovendo || freandoControle) && agora - ultimoDadoControle > SINAL_PERDIDO_MS) {
        sinaisPerdidos++;
        Serial.printf("Failsafe: %lums sem sinal do controle, carrinho parado.\n", agora - ultimoDadoControle);
        pararTudo();   // também trava: só volta a andar depois de soltar tudo
    }

    // A cada 5 s, mostra a taxa de pacotes no monitor serial
    if (agora - inicioPeriodo >= 5000) {
        pacotesPorSegundo = pacotesNoPeriodo * 1000.0f / (agora - inicioPeriodo);
        if (controleBT != nullptr) {
            Serial.printf("Controle: %.0f pacotes/s (media %.0f ms entre pacotes)\n",
                          pacotesPorSegundo, intervaloMedioMs);
        }
        pacotesNoPeriodo = 0;
        inicioPeriodo = agora;
    }
}
#endif

// Motivo do último reinício do ESP (ajuda a achar quedas de energia)
const char* motivoReinicio() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:   return "ligou normalmente";
        case ESP_RST_BROWNOUT:  return "QUEDA DE TENSAO (brownout): alimentacao do ESP fraca";
        case ESP_RST_PANIC:     return "erro no programa (panic)";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:       return "travou (watchdog)";
        case ESP_RST_SW:        return "reinicio pelo programa";
        case ESP_RST_EXT:       return "botao EN / reset externo";
        default:                return "outro";
    }
}

// ==========================================
// 4. SETUP INICIAL DO SISTEMA
// ==========================================
void setup() {
    Serial.begin(115200);
    configurarPinos();
    Serial.printf("Motivo do ultimo reinicio: %s\n", motivoReinicio());

    // Cria a Rede Wi-Fi
    Serial.println("Iniciando Wi-Fi do Astro...");
    WiFi.softAP(ssid, password);
    Serial.print("Rede criada! IP de acesso: ");
    Serial.println(WiFi.softAPIP()); // O IP será 192.168.4.1

#if TEM_CONTROLE_BT
    // Controle Bluetooth: aceita parear e reconecta sozinho os já pareados
    BP32.setup(&aoConectarControle, &aoDesconectarControle);
    BP32.enableVirtualDevice(false);   // sem "mouse virtual" de touchpad (PS4/PS5)
    BP32.enableNewBluetoothConnections(true);
    Serial.println("Bluetooth pronto! Coloque o controle em modo de pareamento.");
#else
    Serial.println("Sem controle Bluetooth (compilado sem a placa esp32_bluepad32).");
#endif

    // ------------------------------------------
    // ROTAS DO SERVIDOR WEB
    // ------------------------------------------

    // Página de controle (HTML, CSS e JS embutidos em pagina.h)
    // "no-cache": o celular sempre pega a versão nova da página depois de gravar o ESP
    auto enviarPagina = []() {
        server.sendHeader("Cache-Control", "no-cache");
        server.send(200, "text/html", index_html);
    };
    server.on("/", HTTP_GET, enviarPagina);
    server.on("/index.html", HTTP_GET, enviarPagina);

    // Rotas de Comandos Motores e Buzina
    // /M?e=<esquerda>&d=<direita>: velocidade de cada lado, de -1023 a 1023,
    // já misturada pela página a partir dos analógicos (acelerador + direção)
    server.on("/M", []() {
        // Enquanto o controle Bluetooth está pilotando, ele tem prioridade
        if (!controleMovendo) {
            int esq = constrain(server.arg("e").toInt(), -1023, 1023);
            int dir = constrain(server.arg("d").toInt(), -1023, 1023);
            if (esq == 0 && dir == 0) {
                pararTudo();
            } else {
                moverMotores(esq, dir);
                manterMotores();
            }
        }
        server.send(200);
    });
    // O "parar" da página vale sempre, até com o controle Bluetooth pilotando
    server.on("/S", []() { pararTudo(); server.send(200); });
    server.on("/H", []() {
        digitalWrite(BUZINA_PIN, HIGH);
        buzinaManual = true;
        ultimoComandoBuzina = millis();
        server.send(200);
    });
    server.on("/Q", []() {
        buzinaManual = false;
        if (!buzinaControle) digitalWrite(BUZINA_PIN, LOW);
        server.send(200);
    });
    // O ping responde qual controle Bluetooth está ligado no carrinho (ou vazio)
    server.on("/ping", []() {
#if TEM_CONTROLE_BT
        server.send(200, "text/plain", modeloControle);
#else
        server.send(200, "text/plain", "");
#endif
    });
    // Diagnóstico: abra http://192.168.4.1/diag no navegador
    server.on("/diag", []() {
        String t = "Astro - diagnostico\n\n";
        t += "Ligado ha: " + String(millis() / 1000) + " s\n";
        t += "Ultimo reinicio: " + String(motivoReinicio()) + "\n";
        t += "Celulares no Wi-Fi: " + String(WiFi.softAPgetStationNum()) + "\n";
#if TEM_CONTROLE_BT
        t += "\nControle Bluetooth: " + (modeloControle.length() ? modeloControle : String("nenhum")) + "\n";
        if (controleBT != nullptr) {
            t += "Pacotes/s: " + String(pacotesPorSegundo, 0) + "\n";
            t += "Media entre pacotes: " + String(intervaloMedioMs, 0) + " ms\n";
            t += "Ultimo pacote ha: " + String(millis() - ultimoDadoControle) + " ms\n";
            t += String("Protecao de sinal perdido: ") + (controleTransmiteSempre ? "ativa" : "inativa (controle so manda dados quando mexe)") + "\n";
        }
        t += "Sinais perdidos: " + String(sinaisPerdidos) + "\n";
        t += "Desconexoes: " + String(desconexoes) + "\n";
#else
        t += "\nSem controle Bluetooth (compilado sem a placa esp32_bluepad32)\n";
#endif
        server.send(200, "text/plain", t);
    });
    server.onNotFound([]() { server.send(404, "text/plain", "Nao encontrado"); });

    // Inicia o servidor
    server.begin();
    Serial.println("Servidor pronto! Astro aguardando ordens.");
}

// ==========================================
// 5. LOOP PRINCIPAL
// ==========================================
void loop() {
    server.handleClient(); // Continua ouvindo o navegador rapidamente

#if TEM_CONTROLE_BT
    // Lê o controle Bluetooth (só faz algo quando chegou dado novo)
    if (BP32.update()) lerControleBT();
    vigiarSinalControle();
#endif

    // Failsafe da página: sem repetição do comando dentro do prazo, desliga sozinho
    unsigned long agora = millis();
    if (motoresAtivos && !controleMovendo && !freandoControle && agora - ultimoComandoMotor > TEMPO_LIMITE_MS) {
        pararTudo();
        Serial.println("Failsafe: sem comando ha 500ms, motores parados.");
    }
    if (buzinaManual && agora - ultimoComandoBuzina > TEMPO_LIMITE_MS) {
        buzinaManual = false;
        if (!buzinaControle) digitalWrite(BUZINA_PIN, LOW);
        Serial.println("Failsafe: buzina desligada.");
    }

    // Dá a vez para as tarefas do Wi-Fi/Bluetooth (evita o watchdog)
    delay(1);
}

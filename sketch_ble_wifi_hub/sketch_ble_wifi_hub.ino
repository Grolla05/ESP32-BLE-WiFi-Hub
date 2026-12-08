/*
 * Central de Automação BLE + Wi-Fi — ESP32 + OLED SSD1306
 * Autor: Felipe Grolla
 *
 * Um único estado (LED PWM, buzzer, relé) controlado por TRÊS entradas:
 *   - botões físicos           (GPIO4 / GPIO16 / GPIO17)
 *   - BLE GATT (NimBLE)        uma característica por atuador: read + write + notify
 *   - REST via Wi-Fi           GET/POST /api/state  (+ página de controle em /)
 * Toda mudança notifica o BLE, redesenha a OLED e aparece no próximo GET.
 *
 * Ligações:
 *   GPIO21 -> SDA da OLED          GPIO22 -> SCL da OLED
 *   GPIO25 -> R 220R -> LED        (PWM LEDC 5 kHz, 8 bits)
 *   GPIO26 -> R 1k -> base Q2 (2N2222) -> buzzer ativo 5 V
 *   GPIO27 -> R 1k -> base Q1 (2N2222) -> bobina do relé 5 V (+ diodo 1N4148)
 *   GPIO4  -> botão LED (ciclar)   GPIO16 -> botão buzzer   GPIO17 -> botão relé
 *   (botões: outro lado no GND, INPUT_PULLUP)
 *
 * Concorrência: os callbacks do NimBLE rodam na task do host BLE (outra task).
 * Eles NÃO mexem no estado: só montam um Comando e fazem xQueueSend na fila.
 * O loop() consome a fila e chama central.aplicaComando() — um único escritor.
 * REST e botões usam a mesma fila, para que a ordem de chegada seja uma só.
 *
 * Coexistência Wi-Fi + BLE: os dois rádios dividem a mesma antena de 2,4 GHz
 * por time-slicing (coexistência por software do ESP-IDF). NUNCA chame
 * WiFi.setSleep(false) com o BLE ligado: o IDF aborta ("Should enable WiFi
 * modem sleep when both WiFi and Bluetooth are enabled").
 *
 * Partição: Minimal SPIFFS (1.9MB APP with OTA) — na padrão o binário ocupa 93% do slot.
 * Lógica testável em estado.*, comando_parser.*, serializacao.*, debounce.*
 * (C++ puro, ver tests/). Credenciais: copie secrets_example.h para secrets.h.
 */

#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <NimBLEDevice.h>
#include "secrets.h"
#include "debounce.h"
#include "estado.h"
#include "comando_parser.h"
#include "serializacao.h"

// ---------------- Hardware ----------------
#define OLED_LARGURA   128
#define OLED_ALTURA     64
#define OLED_ENDERECO 0x3C

const uint8_t PIN_SDA        = 21;
const uint8_t PIN_SCL        = 22;
const uint8_t PIN_LED        = 25;
const uint8_t PIN_BUZZER     = 26;
const uint8_t PIN_RELE       = 27;
const uint8_t PIN_BTN_LED    = 4;
const uint8_t PIN_BTN_BUZZER = 16;
const uint8_t PIN_BTN_RELE   = 17;

const uint32_t LED_FREQ_HZ = 5000;
const uint8_t  LED_RES_BITS = 8;

#define WIFI_RETRY_MS  10000UL
#define TELA_MS         1000UL   // redesenho periódico (RSSI, heap) mesmo sem mudança
#define FILA_TAMANHO      16

// ---------------- BLE ----------------
#define NOME_BLE        "ESP32-Hub"
#define UUID_SERVICO    "7d2a0001-4c3e-4b8a-9f10-2b6d8e5c1a00"
#define UUID_LED        "7d2a0002-4c3e-4b8a-9f10-2b6d8e5c1a00"
#define UUID_BUZZER     "7d2a0003-4c3e-4b8a-9f10-2b6d8e5c1a00"
#define UUID_RELE       "7d2a0004-4c3e-4b8a-9f10-2b6d8e5c1a00"

// ---------------- Objetos globais ----------------
Adafruit_SSD1306 display(OLED_LARGURA, OLED_ALTURA, &Wire, -1);
WebServer servidor(80);
Central central;

Debounce btnLed(40, true), btnBuzzer(40, true), btnRele(40, true);

// Item da fila: POD copiado byte a byte pelo FreeRTOS.
struct ItemFila {
  Origem  origem;
  uint8_t idRest;   // 0 = não é REST; 1..3 = posição no corpo do POST
  Comando cmd;
};
QueueHandle_t fila = nullptr;

NimBLEServer*         servidorBle = nullptr;
NimBLECharacteristic* caracteristica[NUM_ATUADORES] = {nullptr, nullptr, nullptr};

// Contadores escritos pela task BLE (32 bits = escrita atômica no Xtensa).
volatile uint32_t bleInvalidos = 0;
volatile uint32_t filaCheia    = 0;

uint32_t ultimaTentativaWiFi = 0;
uint32_t ultimaTela          = 0;
volatile bool telaSuja       = true;  // também escrito pelos callbacks BLE
bool     servidorIniciado    = false;

// Última ação mostrada na OLED
Origem    ultOrigem  = Origem::Sistema;
Atuador   ultAtuador = Atuador::Led;
StatusCmd ultStatus  = StatusCmd::SemMudanca;

// Status dos comandos REST do POST em andamento (preenchido por processaFila)
StatusCmd statusRest[MAX_COMANDOS_JSON];

// ---------------- Saídas ----------------
void notificaBle(Atuador a) {
  NimBLECharacteristic* c = caracteristica[(uint8_t)a];
  if (!c) return;
  uint8_t v = estadoParaByte(central.estado(), a);
  c->setValue(&v, 1);
  c->notify();
}

// Reflete no hardware e no BLE só o que mudou (máscara de aplicaComando).
void aplicaSaidas(uint8_t mascara) {
  const Estado& e = central.estado();
  if (mascara & bitAtuador(Atuador::Led))    ledcWrite(PIN_LED, e.led);
  if (mascara & bitAtuador(Atuador::Buzzer)) digitalWrite(PIN_BUZZER, e.buzzer ? HIGH : LOW);
  if (mascara & bitAtuador(Atuador::Rele))   digitalWrite(PIN_RELE, e.rele ? HIGH : LOW);
  for (uint8_t i = 0; i < NUM_ATUADORES; i++) {
    if (mascara & (1u << i)) notificaBle((Atuador)i);
  }
  if (mascara) telaSuja = true;
}

// ---------------- Fila de comandos ----------------
bool enfileira(Origem origem, const Comando& cmd, uint8_t idRest = 0) {
  ItemFila it;
  it.origem = origem;
  it.idRest = idRest;
  it.cmd    = cmd;
  if (xQueueSend(fila, &it, 0) != pdTRUE) {
    filaCheia++;
    return false;
  }
  return true;
}

// Único lugar que chama aplicaComando (sempre na task do loop).
void processaFila() {
  ItemFila it;
  while (xQueueReceive(fila, &it, 0) == pdTRUE) {
    Resultado r = central.aplicaComando(it.origem, it.cmd);
    aplicaSaidas(r.mascara);

    // Write BLE recusado: a característica ficou com o valor que o cliente escreveu.
    // Reescreve o valor real e notifica, para o app não mostrar um estado falso.
    if (it.origem == Origem::Ble && r.status != StatusCmd::Aplicado) notificaBle(it.cmd.alvo);

    if (it.idRest >= 1 && it.idRest <= MAX_COMANDOS_JSON) statusRest[it.idRest - 1] = r.status;

    ultOrigem  = it.origem;
    ultAtuador = it.cmd.alvo;
    ultStatus  = r.status;
    telaSuja   = true;
    Serial.printf("[%s] %s -> %s (v%lu)\n", nomeOrigem(it.origem), nomeAtuador(it.cmd.alvo),
                  nomeStatus(r.status), (unsigned long)central.estado().versao);
  }
}

// ---------------- BLE ----------------
class CallbacksAtuador : public NimBLECharacteristicCallbacks {
 public:
  explicit CallbacksAtuador(Atuador a) : alvo_(a) {}

  // Roda na task do NimBLE: só traduz e enfileira.
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override {
    (void)info;
    NimBLEAttValue v = c->getValue();
    Comando cmd;
    if (!parseComandoBle(alvo_, v.data(), v.size(), cmd)) {
      bleInvalidos++;
      return;
    }
    cmd.carimbo = millis();
    enfileira(Origem::Ble, cmd);
  }

 private:
  Atuador alvo_;
};

class CallbacksServidor : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    (void)s;
    (void)info;
    telaSuja = true;
    NimBLEDevice::startAdvertising();  // aceita mais de um celular conectado
  }
  void onDisconnect(NimBLEServer* s, NimBLEConnInfo& info, int motivo) override {
    (void)s;
    (void)info;
    (void)motivo;
    telaSuja = true;
    NimBLEDevice::startAdvertising();
  }
};

CallbacksAtuador cbLed(Atuador::Led), cbBuzzer(Atuador::Buzzer), cbRele(Atuador::Rele);
CallbacksServidor cbServidor;

void iniciaBle() {
  NimBLEDevice::init(NOME_BLE);
  servidorBle = NimBLEDevice::createServer();
  servidorBle->setCallbacks(&cbServidor);

  NimBLEService* svc = servidorBle->createService(UUID_SERVICO);
  const char* uuids[NUM_ATUADORES] = {UUID_LED, UUID_BUZZER, UUID_RELE};
  NimBLECharacteristicCallbacks* cbs[NUM_ATUADORES] = {&cbLed, &cbBuzzer, &cbRele};
  for (uint8_t i = 0; i < NUM_ATUADORES; i++) {
    caracteristica[i] = svc->createCharacteristic(
        uuids[i], NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE |
                      NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::NOTIFY);
    caracteristica[i]->setCallbacks(cbs[i]);
    uint8_t v = estadoParaByte(central.estado(), (Atuador)i);
    caracteristica[i]->setValue(&v, 1);
  }
  svc->start();

  // UUID de 128 bits + nome não cabem nos 31 bytes do anúncio: nome vai na scan response.
  NimBLEAdvertisementData anuncio, resposta;
  anuncio.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  anuncio.addServiceUUID(NimBLEUUID(UUID_SERVICO));
  resposta.setName(NOME_BLE);
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setAdvertisementData(anuncio);
  adv->setScanResponseData(resposta);
  adv->enableScanResponse(true);
  adv->start();
}

// ---------------- REST ----------------
static const char PAGINA[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Central BLE + Wi-Fi</title>
<style>body{font-family:sans-serif;max-width:420px;margin:20px auto;padding:0 12px}
button{font-size:1.1em;margin:4px;padding:10px 14px}pre{background:#eee;padding:8px;white-space:pre-wrap}</style></head>
<body><h2>Central BLE + Wi-Fi</h2>
<p>LED: <input type="range" id="led" min="0" max="255" onchange="env({led:+this.value})"> <span id="pct"></span></p>
<p><button onclick="env({buzzer:'toggle'})">Buzzer</button><button onclick="env({rele:'toggle'})">Rel&eacute;</button></p>
<pre id="st">...</pre>
<script>
function mostra(e){document.getElementById('led').value=e.led;document.getElementById('pct').textContent=e.led_pct+'%';
document.getElementById('st').textContent=JSON.stringify(e,null,1);}
function env(c){fetch('/api/state',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(c)})
.then(r=>r.json()).then(j=>mostra(j.estado||j));}
function ler(){fetch('/api/state').then(r=>r.json()).then(mostra).catch(()=>{});}
ler();setInterval(ler,1000);
</script></body></html>)HTML";

void cabecalhosCors() {
  servidor.sendHeader("Access-Control-Allow-Origin", "*");
  servidor.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  servidor.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

void handleGetEstado() {
  char buf[256];
  estadoParaJson(central.estado(), buf, sizeof buf);
  cabecalhosCors();
  servidor.send(200, "application/json", buf);
}

// Aceita JSON ({"led":128,"rele":"toggle"} / {"cmd":"buzzer on"}) ou texto ("led 64").
void handlePostEstado() {
  cabecalhosCors();
  const String corpo = servidor.arg("plain");
  Comando cmds[MAX_COMANDOS_JSON];
  int n = 0;
  if (corpo.length() > 0 && corpo[0] == '{') {
    n = parseComandoJson(corpo.c_str(), corpo.length(), cmds, MAX_COMANDOS_JSON);
  } else if (parseComandoTexto(corpo.c_str(), cmds[0])) {
    n = 1;
  }
  if (n == 0) {
    servidor.send(400, "application/json", "{\"erro\":\"comando invalido\"}");
    return;
  }

  const uint32_t agora = millis();
  for (int i = 0; i < n; i++) {
    statusRest[i] = StatusCmd::Invalido;
    cmds[i].carimbo = agora;
    if (!enfileira(Origem::Rest, cmds[i], (uint8_t)(i + 1))) {
      servidor.send(503, "application/json", "{\"erro\":\"fila cheia\"}");
      return;
    }
  }
  // O handler roda na task do loop: consumir a fila aqui mantém um único escritor
  // e permite responder já com o estado novo.
  processaFila();

  char buf[384];
  respostaPostJson(central.estado(), statusRest, n, buf, sizeof buf);
  servidor.send(200, "application/json", buf);
}

void iniciaServidor() {
  servidor.on("/", HTTP_GET, []() { servidor.send_P(200, "text/html", PAGINA); });
  servidor.on("/api/state", HTTP_GET, handleGetEstado);
  servidor.on("/api/state", HTTP_POST, handlePostEstado);
  servidor.on("/api/state", HTTP_OPTIONS, []() {
    cabecalhosCors();
    servidor.send(204);
  });
  servidor.onNotFound([]() { servidor.send(404, "application/json", "{\"erro\":\"rota\"}"); });
  servidor.begin();
  servidorIniciado = true;
}

// ---------------- Wi-Fi ----------------
// Não bloqueante: tenta de novo a cada WIFI_RETRY_MS, nunca trava o loop.
void garantirWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!servidorIniciado) {
      iniciaServidor();
      Serial.printf("REST em http://%s/api/state\n", WiFi.localIP().toString().c_str());
      telaSuja = true;
    }
    return;
  }
  if (ultimaTentativaWiFi != 0 && millis() - ultimaTentativaWiFi < WIFI_RETRY_MS) return;
  ultimaTentativaWiFi = millis();
  WiFi.disconnect();
  WiFi.begin(WIFI_SSID, WIFI_SENHA);
  telaSuja = true;
}

// ---------------- Botões ----------------
void lerBotoes() {
  const uint32_t agora = millis();
  struct { Debounce* d; uint8_t pino; Atuador alvo; TipoCmd tipo; } bts[] = {
      {&btnLed, PIN_BTN_LED, Atuador::Led, TipoCmd::Ciclar},
      {&btnBuzzer, PIN_BTN_BUZZER, Atuador::Buzzer, TipoCmd::Alternar},
      {&btnRele, PIN_BTN_RELE, Atuador::Rele, TipoCmd::Alternar},
  };
  for (auto& b : bts) {
    b.d->atualiza(digitalRead(b.pino), agora);
    if (b.d->pressionou()) {
      Comando c;
      c.alvo    = b.alvo;
      c.tipo    = b.tipo;
      c.carimbo = agora;
      enfileira(Origem::Botao, c);
    }
  }
}

// ---------------- OLED ----------------
void desenhar() {
  const Estado& e = central.estado();
  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(WHITE);

  display.setCursor(0, 0);
  display.printf("CENTRAL BLE+WiFi v%lu", (unsigned long)e.versao);

  // LED: barra proporcional ao duty
  display.setCursor(0, 12);
  display.printf("LED %3u%%", (unsigned)ledPercentual(e.led));
  display.drawRect(54, 12, 74, 8, WHITE);
  display.fillRect(56, 14, (70 * e.led) / 255, 4, WHITE);

  display.setCursor(0, 23);
  display.printf("BUZ %-3s  RELE %-3s", e.buzzer ? "ON" : "off", e.rele ? "ON" : "off");

  display.setCursor(0, 34);
  display.printf("%s %s: %s", nomeOrigem(ultOrigem), nomeAtuador(ultAtuador), nomeStatus(ultStatus));

  display.setCursor(0, 45);
  if (WiFi.status() == WL_CONNECTED) {
    display.printf("%s %ddBm", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    display.print("Wi-Fi conectando...");
  }

  display.setCursor(0, 56);
  display.printf("BLE:%u heap:%luk", servidorBle ? (unsigned)servidorBle->getConnectedCount() : 0u,
                 (unsigned long)(ESP.getFreeHeap() / 1024));
  display.display();
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);

  pinMode(PIN_BTN_LED, INPUT_PULLUP);
  pinMode(PIN_BTN_BUZZER, INPUT_PULLUP);
  pinMode(PIN_BTN_RELE, INPUT_PULLUP);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_RELE, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  digitalWrite(PIN_RELE, LOW);
  ledcAttach(PIN_LED, LED_FREQ_HZ, LED_RES_BITS);  // API LEDC do core 3.x
  ledcWrite(PIN_LED, 0);

  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ENDERECO)) {
    Serial.println(F("OLED nao encontrada (confira fios e endereco)."));
    for (;;) delay(1000);
  }
  display.clearDisplay();
  display.display();

  fila = xQueueCreate(FILA_TAMANHO, sizeof(ItemFila));
  if (!fila) {
    Serial.println(F("Sem RAM para a fila de comandos."));
    for (;;) delay(1000);
  }

  Serial.printf("Heap livre antes dos radios: %lu\n", (unsigned long)ESP.getFreeHeap());
  WiFi.mode(WIFI_STA);   // modem sleep fica LIGADO (obrigatório com BLE)
  iniciaBle();
  Serial.printf("Heap livre com Wi-Fi + BLE: %lu (minimo %lu)\n",
                (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap());
}

void loop() {
  garantirWiFi();
  lerBotoes();
  processaFila();

  uint8_t m = central.verificaTimeouts(millis());
  if (m) {
    aplicaSaidas(m);
    ultOrigem  = Origem::Sistema;
    ultAtuador = Atuador::Buzzer;
    ultStatus  = StatusCmd::Aplicado;
  }

  if (servidorIniciado) servidor.handleClient();

  if (telaSuja || millis() - ultimaTela >= TELA_MS) {
    ultimaTela = millis();
    telaSuja   = false;
    desenhar();
  }
}

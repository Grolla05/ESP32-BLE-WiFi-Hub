<div align="center">

# 📡 Central BLE + Wi-Fi

**Uma central de automação no ESP32 com um único estado e três jeitos de mandar nele: botões físicos, Bluetooth Low Energy e uma API REST pelo Wi-Fi**

[![Arduino](https://img.shields.io/badge/Arduino-ESP32-00979D?style=for-the-badge&logo=Arduino&logoColor=white)](https://www.arduino.cc/)
[![C++](https://img.shields.io/badge/C%2B%2B-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white)](https://isocpp.org/)
[![Bluetooth](https://img.shields.io/badge/BLE-NimBLE-0082FC?style=for-the-badge&logo=bluetooth&logoColor=white)](https://github.com/h2zero/NimBLE-Arduino)
[![CI](https://github.com/Grolla05/ESP32-BLE-WiFi-Hub/actions/workflows/ci.yml/badge.svg)](https://github.com/Grolla05/ESP32-BLE-WiFi-Hub/actions/workflows/ci.yml)

</div>

---

> **Status:** 🟡 software pronto. Firmware, esquemático e **65 testes automatizados** da lógica estão prontos, e o CI compila o firmware para ESP32 a cada push. **Falta só** montar o circuito com base no esquemático LTspice e testar na placa (BLE pelo celular, REST pelo navegador e os botões ao mesmo tempo).

## 📋 Descrição

A **Central BLE + Wi-Fi** controla três atuadores: um **LED com brilho PWM**, um **buzzer** e um **relé** (os dois últimos chaveados por transistor). O que torna o projeto interessante não são os atuadores, e sim **quem manda neles**: três entradas diferentes alteram o mesmo estado ao mesmo tempo.

| Entrada | Como chega | Onde roda |
|---|---|---|
| 🔘 Botões físicos | GPIO com debounce | task do `loop()` |
| 📱 BLE GATT | write numa característica por atuador | task do host NimBLE |
| 🌐 REST | `POST /api/state` pelo Wi-Fi | task do `loop()` (`WebServer`) |

Todas viram um `Comando` e passam por **uma única função**, `Central::aplicaComando(origem, cmd)`. Ela decide se o comando é aplicado, ignorado ou bloqueado e devolve uma máscara do que mudou. A partir dessa máscara o firmware **notifica o BLE**, **redesenha a OLED** e o próximo `GET /api/state` já mostra o valor novo. Não importa por onde a mudança entrou: os três "espelhos" ficam iguais.

---

## 🧠 Arquitetura

```
 Botões ──┐
          │  Comando + carimbo (millis)
 BLE ─────┼──► xQueueSend ──► [ fila FreeRTOS ] ──► loop(): processaFila()
 (outra   │                                              │
  task)   │                                    central.aplicaComando(origem, cmd)
 REST ────┘                                              │ máscara do que mudou
                                       ┌─────────────────┼──────────────────┐
                                  ledcWrite/GPIO     notify BLE        OLED + GET
```

- **Um só escritor.** Os callbacks do NimBLE rodam na task do host BLE, não no `loop()`. Se eles mexessem no estado direto, uma escrita BLE e um POST simultâneos poderiam se atropelar. Por isso o callback só traduz os bytes em `Comando` e faz `xQueueSend`; quem chama `aplicaComando` é sempre o `loop()`.
- **Mesma fila para todos.** Botões e REST também passam pela fila, então existe uma única ordem de chegada. O handler do POST consome a fila na hora (ele roda na mesma task do loop) para responder já com o estado novo.
- **Write BLE recusado.** Se um write é bloqueado ou inválido, a característica ficaria com o valor que o celular escreveu. O firmware reescreve o valor real e notifica, para o app não mostrar um estado falso.

### Regras de prioridade (último-vence)

`aplicaComando` aplica as regras nesta ordem:

| # | Regra | Resultado |
|:---:|---|---|
| 1 | Tipo/valor não faz sentido para o atuador (LED 300, `+` no relé…) | `invalido` |
| 2 | Carimbo mais antigo que o último aplicado naquele atuador | `obsoleto` |
| 3 | BLE/REST até **3 s** depois de um botão físico no mesmo atuador | `bloqueado` |
| 4 | Valor igual ao atual | `sem_mudanca` (não notifica) |
| 5 | Caso contrário | `aplicado`, `versao++` |

O botão vence porque **quem está do lado da placa tem prioridade**: se alguém desliga o relé na mão, um app esquecido aberto não liga de volta no segundo seguinte. A trava é por atuador. Fora dela, vale o **último comando** (pelo carimbo, seguro contra o estouro do `millis()`). O buzzer ainda tem um **timeout de segurança de 30 s** aplicado pela origem `sistema`, que ignora a trava.

---

## 📱 BLE GATT

Nome anunciado: **`ESP32-Hub`**. Teste com o **nRF Connect** (Android/iOS).

| Característica | UUID | Propriedades | Valor |
|---|---|---|---|
| Serviço | `7d2a0001-4c3e-4b8a-9f10-2b6d8e5c1a00` | — | — |
| LED | `7d2a0002-…-2b6d8e5c1a00` | read · write · write-nr · notify | 1 byte: brilho `0`–`255` |
| Buzzer | `7d2a0003-…-2b6d8e5c1a00` | read · write · write-nr · notify | `0` desliga · `1` liga · `2` alterna |
| Relé | `7d2a0004-…-2b6d8e5c1a00` | read · write · write-nr · notify | `0` desliga · `1` liga · `2` alterna |

Writes com mais de 1 byte são lidos como **texto** (`toggle`, `on`, `off`, `128`, `+`, `-`), útil no campo "Text" do nRF Connect. Assine as notificações para ver as mudanças feitas pelos botões e pelo REST.

## 🌐 API REST

| Método | Rota | Descrição |
|---|---|---|
| `GET` | `/` | Página de controle (slider do LED, botões de buzzer e relé) |
| `GET` | `/api/state` | Estado atual em JSON |
| `POST` | `/api/state` | Aplica um ou mais comandos (JSON ou texto) |

```bash
curl http://<ip>/api/state
# {"led":128,"led_pct":50,"buzzer":false,"rele":true,"versao":7,
#  "origem":{"led":"ble","buzzer":"sistema","rele":"botao"}}

curl -X POST http://<ip>/api/state -d '{"led":255,"rele":"toggle"}'
# {"resultados":["aplicado","bloqueado"],"estado":{...}}

curl -X POST http://<ip>/api/state -d 'buzzer on'          # texto também vale
curl -X POST http://<ip>/api/state -d '{"cmd":"led +"}'
```

Valores aceitos por atuador: número, `true`/`false`, `"on"`/`"off"`/`"toggle"` e, no LED, `"+"`, `"-"` e `"ciclar"`. Chaves desconhecidas são ignoradas, então dá para reenviar o próprio JSON do GET. Um valor inválido rejeita o corpo inteiro (`400`), sem aplicar nada pela metade.

---

## ⚙️ Componentes Utilizados

| Quantidade | Componente | Especificação |
|:---:|---|---|
| 1x | ESP32 DevKit | ESP32-WROOM-32 (Wi-Fi 2,4 GHz + Bluetooth LE) |
| 1x | Display OLED SSD1306 | 128×64, I2C, endereço `0x3C` |
| 1x | LED 5 mm + resistor 220 Ω | Brilho por PWM (LEDC 5 kHz, 8 bits) |
| 1x | Buzzer ativo 5 V | Chaveado por transistor |
| 1x | Módulo/relé 5 V | Bobina chaveada por transistor |
| 2x | Transistor NPN 2N2222 (ou BC547) | Drivers do buzzer e do relé |
| 2x | Resistor 1 kΩ | Base dos transistores |
| 1x | Diodo 1N4148 | Roda livre da bobina do relé |
| 3x | Push button | LED (ciclar), buzzer, relé |
| 2x | Resistor 4,7 kΩ *(opcional)* | Pull-up de SDA/SCL |

## 🔌 Ligações

| ESP32 | Ligação |
|---|---|
| GPIO21 / GPIO22 | SDA / SCL da OLED |
| GPIO25 | 220 Ω → anodo do LED (catodo no GND) |
| GPIO26 | 1 kΩ → base Q2; buzzer entre 5 V e coletor; emissor no GND |
| GPIO27 | 1 kΩ → base Q1; bobina do relé entre 5 V e coletor; 1N4148 com catodo no 5 V |
| GPIO4 / GPIO16 / GPIO17 | Botões LED / buzzer / relé até o GND (`INPUT_PULLUP`) |
| 3V3 / VIN / GND | OLED / 5 V do USB para buzzer e relé / GND comum |

Pinos escolhidos fora dos *strapping pins* (0, 2, 12, 15) e dos GPIO 34–39 (só entrada).

## 📐 Esquemático

Arquivo LTspice: [`Esquemático/ble_wifi_hub.asc`](Esquemático/ble_wifi_hub.asc), com símbolos próprios (`ESP32_HUB.asy`, `OLED_I2C.asy`, `BTN.asy`) e modelos de simulação em `modelos_simulacao.lib`. A simulação (`.tran 8m`) mostra o PWM do LED, o buzzer ligando em 2 ms e o relé em 4 ms, com o diodo de roda livre segurando o pico da bobina.

---

## 📶 Coexistência Wi-Fi + BLE

O ESP32 tem **um rádio e uma antena** de 2,4 GHz para os dois protocolos. O ESP-IDF alterna entre Wi-Fi e BLE por **time-slicing** (coexistência por software), o que traz consequências práticas:

- **Latência maior** nos dois lados: um write BLE pode esperar uma janela do Wi-Fi e vice-versa. Para botões e relé (escala de centenas de ms) isso não é perceptível; para streaming seria.
- **Throughput menor** do Wi-Fi enquanto há conexão BLE ativa. Uma API REST pequena como esta não sente.
- **Modem sleep obrigatório.** Com BLE ligado, `WiFi.setSleep(false)` faz o IDF abortar. O firmware nunca desliga o modem sleep.
- O anúncio BLE separa o UUID de 128 bits (anúncio) do nome (scan response), porque os dois juntos passam dos 31 bytes do pacote.

## 💾 Memória e partição

- **NimBLE em vez do Bluedroid.** A pilha BLE padrão do core (Bluedroid) usa por volta de 100 KB a mais de RAM e bem mais flash; junto com Wi-Fi + `WebServer` o heap fica apertado. O NimBLE-Arduino resolve as duas coisas.
- **RAM:** o firmware imprime no Serial o heap livre antes e depois de ligar os rádios (`ESP.getFreeHeap()` / `getMinFreeHeap()`), e a OLED mostra o heap ao vivo. É o número para conferir na placa, junto com o teste de 1 h sem queda de heap.
- **Flash (medido no CI):** o firmware tem **1.225.312 bytes**. Na partição padrão *Default 4MB with spiffs* (slots de app de 1,25 MB) isso dá **93%** do slot, margem curta demais para crescer. Por isso o projeto usa **Minimal SPIFFS (1.9MB APP with OTA)**: o mesmo binário ocupa cerca de 63% do slot e os **dois slots de app continuam existindo, então OTA segue possível**. Evite *Huge APP*, que elimina o segundo slot.
- **RAM estática (medida no CI):** 56 KB de variáveis globais (17%), sobrando ~265 KB para heap/pilhas antes de Wi-Fi e BLE alocarem seus buffers em tempo de execução.
- **No Arduino IDE:** *Ferramentas → Partition Scheme → Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)*. O `sketch.yaml` já fixa isso para o `arduino-cli`.
- O estado inteiro é uma `struct` de poucos bytes; nada de `String` na lógica, e as respostas JSON são montadas em buffers fixos.

---

## 💻 Firmware

```
sketch_ble_wifi_hub/
├── sketch_ble_wifi_hub.ino   # cola: GPIO, PWM, NimBLE, WebServer, OLED, fila
├── estado.h / .cpp           # struct Estado + Central::aplicaComando (regras)
├── comando_parser.h / .cpp   # texto, JSON do REST e bytes do BLE -> Comando
├── serializacao.h / .cpp     # estado -> JSON, byte BLE e % do LED
├── debounce.h / .cpp         # debounce dos botões
├── secrets_example.h         # copie para secrets.h
└── sketch.yaml               # core esp32 3.1.1 + libs com versão fixa
```

Bibliotecas: `NimBLE-Arduino 2.2.3`, `ArduinoJson 7.4.2`, `Adafruit SSD1306`, `Adafruit GFX` (versões exatas no `sketch.yaml`). `WiFi` e `WebServer` vêm com o core.

**Para gravar:** copie `secrets_example.h` para `secrets.h`, preencha SSID/senha (rede 2,4 GHz), selecione **ESP32 Dev Module** no Arduino IDE (core 3.x), escolha a partição **Minimal SPIFFS (1.9MB APP with OTA)** e grave. O IP aparece no Serial e na OLED.

## 🧪 Testes

Toda a lógica (estado, regras de prioridade, parser, serialização, debounce) é C++ puro, sem `Arduino.h`, e roda no PC sem placa:

```bash
make -C tests            # Linux / macOS / CI
mingw32-make -C tests    # Windows (MSYS2)
```

| Suíte | Testes | Cobre |
|---|:---:|---|
| `test_estado` | 28 | aplicação, trava do botão, obsoleto, estouro do `millis()`, timeout do buzzer |
| `test_parser` | 23 | texto, JSON (inválido rejeita tudo), bytes e texto do BLE |
| `test_serializacao` | 9 | JSON do GET/POST, ida e volta GET→POST, fluxo das 3 entradas pela fila |
| `test_debounce` | 5 | debounce dos botões |

O CI (GitHub Actions) roda a suíte e compila o firmware para ESP32 em todo push e pull request.

---

## ✅ Status

- [x] Firmware, testes automatizados, esquemático e documentação
- [ ] Montagem do circuito com base no esquemático LTspice
- [ ] Teste na placa: BLE (nRF Connect), REST (navegador/curl) e botões simultâneos
- [ ] Medir heap livre com Wi-Fi + BLE e conferir estabilidade por 1 h

## 👤 Autor

| [<img src="https://github.com/Grolla05.png" width="80"><br>**Felipe Grolla Freitas**](https://github.com/Grolla05) |
| :---: |

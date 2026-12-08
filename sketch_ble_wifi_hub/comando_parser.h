#pragma once
// Traduz o que chega de fora (texto, JSON do REST, bytes do BLE) em Comando.
// C++ puro (ArduinoJson é header-only): testável no host.
// O carimbo NÃO é preenchido aqui: quem recebe (callback BLE / handler HTTP) põe millis().
#include <stddef.h>
#include <stdint.h>
#include "estado.h"

constexpr int MAX_COMANDOS_JSON = NUM_ATUADORES;

// "led", "buzzer", "rele"/"relé" (sem diferenciar maiúsculas). Aceita também "luz".
bool parseAlvo(const char* txt, Atuador& out);

// Ação aplicada a um alvo: "on", "off", "toggle", "+", "-", "ciclar" ou número.
// Em português também: "liga", "desliga", "alterna".
bool parseAcao(Atuador alvo, const char* txt, Comando& out);

// Texto livre: "led 128", "led=128", "buzzer on", "rele toggle", "led +".
// Usado pelo POST text/plain e por writes de texto no BLE (ex.: nRF Connect).
bool parseComandoTexto(const char* txt, Comando& out);

// Corpo JSON do POST /api/state. Exemplos:
//   {"led":128}                       {"buzzer":true,"rele":"toggle"}
//   {"led":"+"}                       {"cmd":"rele off"}
// Chaves desconhecidas são ignoradas (permite reenviar o próprio GET).
// Retorna quantos comandos foram gerados (1..MAX) ou 0 se inválido/nenhum alvo.
// Qualquer valor inválido em chave conhecida invalida o corpo todo (nada é aplicado).
int parseComandoJson(const char* json, size_t len, Comando* out, int max);

// Write numa característica BLE do atuador `alvo`.
//  1 byte : LED = brilho 0-255; buzzer/relé = 0 desliga, 1 liga, 2 alterna.
//  >1 byte: interpretado como texto de ação ("toggle", "128", "on"...).
bool parseComandoBle(Atuador alvo, const uint8_t* dados, size_t len, Comando& out);

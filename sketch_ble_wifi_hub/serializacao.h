#pragma once
// Saída do estado para os três "espelhos": REST (JSON), BLE (1 byte) e OLED (texto).
// C++ puro, sem alocação: testável no host.
#include <stddef.h>
#include <stdint.h>
#include "estado.h"

// JSON do GET /api/state, ex.:
// {"led":128,"led_pct":50,"buzzer":false,"rele":true,"versao":7,
//  "origem":{"led":"ble","buzzer":"sistema","rele":"botao"}}
// Retorna o tamanho escrito (sem o '\0') ou 0 se o buffer não couber.
size_t estadoParaJson(const Estado& e, char* buf, size_t tam);

// Valor que vai na característica BLE (read/notify): LED = brilho, outros = 0/1.
uint8_t estadoParaByte(const Estado& e, Atuador a);

// Brilho do LED em % arredondado (0-100).
uint8_t ledPercentual(uint8_t duty);

// Resposta do POST: estado + status de cada comando (na ordem recebida).
// {"resultados":["aplicado","bloqueado"],"estado":{...}}
size_t respostaPostJson(const Estado& e, const StatusCmd* st, int n, char* buf, size_t tam);

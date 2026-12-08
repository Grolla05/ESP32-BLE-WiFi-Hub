#include "serializacao.h"

#include <stdio.h>

uint8_t ledPercentual(uint8_t duty) { return (uint8_t)((duty * 100u + 127u) / 255u); }

uint8_t estadoParaByte(const Estado& e, Atuador a) {
  switch (a) {
    case Atuador::Led:    return e.led;
    case Atuador::Buzzer: return e.buzzer ? 1 : 0;
    case Atuador::Rele:   return e.rele ? 1 : 0;
  }
  return 0;
}

size_t estadoParaJson(const Estado& e, char* buf, size_t tam) {
  if (!buf || tam == 0) return 0;
  int n = snprintf(buf, tam,
                   "{\"led\":%u,\"led_pct\":%u,\"buzzer\":%s,\"rele\":%s,\"versao\":%lu,"
                   "\"origem\":{\"led\":\"%s\",\"buzzer\":\"%s\",\"rele\":\"%s\"}}",
                   (unsigned)e.led, (unsigned)ledPercentual(e.led), e.buzzer ? "true" : "false",
                   e.rele ? "true" : "false", (unsigned long)e.versao,
                   nomeOrigem(e.origem[0]), nomeOrigem(e.origem[1]), nomeOrigem(e.origem[2]));
  if (n < 0 || (size_t)n >= tam) {
    buf[0] = '\0';
    return 0;
  }
  return (size_t)n;
}

size_t respostaPostJson(const Estado& e, const StatusCmd* st, int n, char* buf, size_t tam) {
  if (!buf || tam == 0 || n < 0 || (n > 0 && !st)) return 0;
  size_t pos = 0;
  auto escreve = [&](const char* s) {
    int k = snprintf(buf + pos, tam - pos, "%s", s);
    if (k < 0 || (size_t)k >= tam - pos) return false;
    pos += (size_t)k;
    return true;
  };
  bool ok = escreve("{\"resultados\":[");
  for (int i = 0; ok && i < n; i++) {
    ok = (i == 0 || escreve(",")) && escreve("\"") && escreve(nomeStatus(st[i])) && escreve("\"");
  }
  ok = ok && escreve("],\"estado\":");
  if (ok) {
    size_t k = estadoParaJson(e, buf + pos, tam - pos);
    ok = k > 0;
    pos += k;
  }
  ok = ok && escreve("}");
  if (!ok) {
    buf[0] = '\0';
    return 0;
  }
  return pos;
}

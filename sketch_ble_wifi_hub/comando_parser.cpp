#include "comando_parser.h"

#include <ArduinoJson.h>
#include <ctype.h>
#include <string.h>

namespace {

// Copia [ini, fim) para buf em minúsculas, sem espaços nas pontas.
bool normaliza(const char* ini, const char* fim, char* buf, size_t tam) {
  while (ini < fim && isspace((unsigned char)*ini)) ini++;
  while (fim > ini && isspace((unsigned char)fim[-1])) fim--;
  size_t n = (size_t)(fim - ini);
  if (n == 0 || n >= tam) return false;
  for (size_t i = 0; i < n; i++) buf[i] = (char)tolower((unsigned char)ini[i]);
  buf[n] = '\0';
  return true;
}

bool igual(const char* a, const char* b) { return strcmp(a, b) == 0; }

// Inteiro decimal sem sinal, só dígitos.
bool numero(const char* s, long& out) {
  if (!*s) return false;
  long v = 0;
  for (; *s; s++) {
    if (!isdigit((unsigned char)*s)) return false;
    v = v * 10 + (*s - '0');
    if (v > 100000) return false;
  }
  out = v;
  return true;
}

bool montaDefinir(Atuador alvo, long v, Comando& out) {
  const long max = alvo == Atuador::Led ? 255 : 1;
  if (v < 0 || v > max) return false;
  out.alvo  = alvo;
  out.tipo  = TipoCmd::Definir;
  out.valor = (int16_t)v;
  return true;
}

bool acaoDeVariant(Atuador alvo, JsonVariantConst v, Comando& out) {
  if (v.is<bool>()) return montaDefinir(alvo, v.as<bool>() ? (alvo == Atuador::Led ? 255 : 1) : 0, out);
  if (v.is<long>()) return montaDefinir(alvo, v.as<long>(), out);
  if (v.is<const char*>()) return parseAcao(alvo, v.as<const char*>(), out);
  return false;  // float, null, objeto, array
}

}  // namespace

bool parseAlvo(const char* txt, Atuador& out) {
  if (!txt) return false;
  char b[12];
  if (!normaliza(txt, txt + strlen(txt), b, sizeof b)) return false;
  if (igual(b, "led") || igual(b, "luz")) { out = Atuador::Led; return true; }
  if (igual(b, "buzzer") || igual(b, "buz")) { out = Atuador::Buzzer; return true; }
  // "relé" em UTF-8 vira "rel\xc3\xa9"
  if (igual(b, "rele") || igual(b, "rel\xc3\xa9") || igual(b, "relay")) { out = Atuador::Rele; return true; }
  return false;
}

bool parseAcao(Atuador alvo, const char* txt, Comando& out) {
  if (!txt) return false;
  char b[12];
  if (!normaliza(txt, txt + strlen(txt), b, sizeof b)) return false;

  long v;
  if (numero(b, v)) return montaDefinir(alvo, v, out);
  if (igual(b, "on") || igual(b, "liga") || igual(b, "true"))
    return montaDefinir(alvo, alvo == Atuador::Led ? 255 : 1, out);
  if (igual(b, "off") || igual(b, "desliga") || igual(b, "false"))
    return montaDefinir(alvo, 0, out);

  out.alvo  = alvo;
  out.valor = 0;
  if (igual(b, "toggle") || igual(b, "alterna")) { out.tipo = TipoCmd::Alternar; return true; }
  if (alvo != Atuador::Led) return false;
  if (igual(b, "+") || igual(b, "up")) { out.tipo = TipoCmd::Incrementar; return true; }
  if (igual(b, "-") || igual(b, "down")) { out.tipo = TipoCmd::Decrementar; return true; }
  if (igual(b, "ciclar") || igual(b, "cycle")) { out.tipo = TipoCmd::Ciclar; return true; }
  return false;
}

bool parseComandoTexto(const char* txt, Comando& out) {
  if (!txt) return false;
  // separador: '=' ou o primeiro espaço
  const char* sep = strchr(txt, '=');
  if (!sep) {
    const char* p = txt;
    while (*p && isspace((unsigned char)*p)) p++;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (!*p) return false;
    sep = p;
  }
  char alvoTxt[12];
  if (!normaliza(txt, sep, alvoTxt, sizeof alvoTxt)) return false;
  Atuador alvo;
  if (!parseAlvo(alvoTxt, alvo)) return false;
  return parseAcao(alvo, sep + 1, out);
}

int parseComandoJson(const char* json, size_t len, Comando* out, int max) {
  if (!json || !out || max <= 0 || len == 0) return 0;
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return 0;
  JsonObjectConst obj = doc.as<JsonObjectConst>();
  if (obj.isNull()) return 0;

  // Forma alternativa: {"cmd":"led toggle"}
  JsonVariantConst cmd = obj["cmd"];
  if (!cmd.isNull()) {
    if (!cmd.is<const char*>()) return 0;
    return parseComandoTexto(cmd.as<const char*>(), out[0]) ? 1 : 0;
  }

  static const Atuador ordem[] = {Atuador::Led, Atuador::Buzzer, Atuador::Rele};
  int n = 0;
  for (Atuador a : ordem) {
    JsonVariantConst v = obj[nomeAtuador(a)];
    if (v.isNull()) continue;
    if (n >= max) return 0;
    if (!acaoDeVariant(a, v, out[n])) return 0;
    n++;
  }
  return n;
}

bool parseComandoBle(Atuador alvo, const uint8_t* dados, size_t len, Comando& out) {
  if (!dados || len == 0 || (uint8_t)alvo >= NUM_ATUADORES) return false;
  if (len == 1) {
    const uint8_t b = dados[0];
    if (alvo == Atuador::Led) return montaDefinir(alvo, b, out);
    if (b == 2) {
      out.alvo  = alvo;
      out.tipo  = TipoCmd::Alternar;
      out.valor = 0;
      return true;
    }
    return montaDefinir(alvo, b, out);
  }
  char txt[16];
  if (len >= sizeof txt) return false;
  memcpy(txt, dados, len);
  txt[len] = '\0';
  return parseAcao(alvo, txt, out);
}

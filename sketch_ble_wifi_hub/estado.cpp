#include "estado.h"

namespace {

// Comparação segura com o estouro do millis() (~49,7 dias).
bool antesDe(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

bool ehRemota(Origem o) { return o == Origem::Ble || o == Origem::Rest; }

uint8_t proximoNivel(uint8_t atual) {
  if (atual < 64) return 64;
  if (atual < 128) return 128;
  if (atual < 255) return 255;
  return 0;
}

}  // namespace

Central::Central(const ConfigCentral& cfg) : cfg_(cfg) {}

Resultado Central::aplicaComando(Origem origem, const Comando& cmd) {
  Resultado r;
  const uint8_t idx = (uint8_t)cmd.alvo;
  if (idx >= NUM_ATUADORES) return r;  // Invalido

  // 1) validação + cálculo do valor desejado (sem tocar no estado ainda)
  int novo = 0;
  if (cmd.alvo == Atuador::Led) {
    switch (cmd.tipo) {
      case TipoCmd::Definir:
        if (cmd.valor < 0 || cmd.valor > 255) return r;
        novo = cmd.valor;
        break;
      case TipoCmd::Alternar:
        novo = e_.led > 0 ? 0 : e_.ultimoBrilho;
        break;
      case TipoCmd::Incrementar:
        novo = e_.led + cfg_.passoLed;
        if (novo > 255) novo = 255;
        break;
      case TipoCmd::Decrementar:
        novo = e_.led - cfg_.passoLed;
        if (novo < 0) novo = 0;
        break;
      case TipoCmd::Ciclar:
        novo = proximoNivel(e_.led);
        break;
    }
  } else {
    const bool atual = cmd.alvo == Atuador::Buzzer ? e_.buzzer : e_.rele;
    switch (cmd.tipo) {
      case TipoCmd::Definir:
        if (cmd.valor != 0 && cmd.valor != 1) return r;
        novo = cmd.valor;
        break;
      case TipoCmd::Alternar:
        novo = atual ? 0 : 1;
        break;
      default:
        return r;  // Incrementar/Decrementar/Ciclar não existem para liga/desliga
    }
  }

  // 2) último-vence pelo carimbo: comando que ficou para trás na fila é descartado
  if (e_.temCarimbo[idx] && antesDe(cmd.carimbo, e_.carimbo[idx])) {
    r.status = StatusCmd::Obsoleto;
    return r;
  }

  // 3) prioridade do botão físico: quem está do lado da placa manda por alguns segundos
  if (ehRemota(origem) && e_.origem[idx] == Origem::Botao && e_.temCarimbo[idx] &&
      (uint32_t)(cmd.carimbo - e_.carimbo[idx]) < cfg_.travaLocalMs) {
    r.status = StatusCmd::BloqueadoPrioridade;
    return r;
  }

  // 4) sem mudança: não incrementa versão nem notifica
  int atualInt = cmd.alvo == Atuador::Led ? e_.led
               : cmd.alvo == Atuador::Buzzer ? (int)e_.buzzer : (int)e_.rele;
  if (novo == atualInt) {
    r.status = StatusCmd::SemMudanca;
    return r;
  }

  // 5) aplica
  switch (cmd.alvo) {
    case Atuador::Led:
      e_.led = (uint8_t)novo;
      if (novo > 0) e_.ultimoBrilho = (uint8_t)novo;
      break;
    case Atuador::Buzzer:
      e_.buzzer = novo != 0;
      if (e_.buzzer) e_.buzzerLigadoEm = cmd.carimbo;
      break;
    case Atuador::Rele:
      e_.rele = novo != 0;
      break;
  }
  e_.origem[idx]     = origem;
  e_.carimbo[idx]    = cmd.carimbo;
  e_.temCarimbo[idx] = true;
  e_.versao++;

  r.status  = StatusCmd::Aplicado;
  r.mascara = bitAtuador(cmd.alvo);
  return r;
}

uint8_t Central::verificaTimeouts(uint32_t agora) {
  if (!e_.buzzer || cfg_.buzzerMaxMs == 0) return 0;
  if ((uint32_t)(agora - e_.buzzerLigadoEm) < cfg_.buzzerMaxMs) return 0;
  Comando c;
  c.alvo    = Atuador::Buzzer;
  c.tipo    = TipoCmd::Definir;
  c.valor   = 0;
  c.carimbo = agora;
  return aplicaComando(Origem::Sistema, c).mascara;
}

const char* nomeOrigem(Origem o) {
  switch (o) {
    case Origem::Botao:   return "botao";
    case Origem::Ble:     return "ble";
    case Origem::Rest:    return "rest";
    case Origem::Sistema: return "sistema";
  }
  return "?";
}

const char* nomeAtuador(Atuador a) {
  switch (a) {
    case Atuador::Led:    return "led";
    case Atuador::Buzzer: return "buzzer";
    case Atuador::Rele:   return "rele";
  }
  return "?";
}

const char* nomeStatus(StatusCmd s) {
  switch (s) {
    case StatusCmd::Aplicado:            return "aplicado";
    case StatusCmd::SemMudanca:          return "sem_mudanca";
    case StatusCmd::BloqueadoPrioridade: return "bloqueado";
    case StatusCmd::Obsoleto:            return "obsoleto";
    case StatusCmd::Invalido:            return "invalido";
  }
  return "?";
}

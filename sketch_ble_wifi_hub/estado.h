#pragma once
// Estado central da Central BLE + Wi-Fi, em C++ puro (sem Arduino.h): testável no host.
//
// Regra de ouro: o Estado só muda por Central::aplicaComando(origem, cmd).
// Botões, BLE e REST montam um Comando e o entregam (via fila FreeRTOS no firmware);
// quem decide se aplica, ignora ou bloqueia é esta classe.
#include <stddef.h>
#include <stdint.h>

enum class Origem : uint8_t { Botao = 0, Ble, Rest, Sistema };

enum class Atuador : uint8_t { Led = 0, Buzzer, Rele };
constexpr uint8_t NUM_ATUADORES = 3;

// Bit de cada atuador na máscara de mudanças (bit 0 = LED, 1 = buzzer, 2 = relé).
constexpr uint8_t bitAtuador(Atuador a) { return (uint8_t)(1u << (uint8_t)a); }
constexpr uint8_t MASCARA_TODOS = 0x07;

enum class TipoCmd : uint8_t {
  Definir,      // valor absoluto: LED 0-255, buzzer/relé 0 ou 1
  Alternar,     // liga <-> desliga (LED volta ao último brilho não nulo)
  Incrementar,  // só LED: +passo (satura em 255)
  Decrementar,  // só LED: -passo (satura em 0)
  Ciclar        // só LED: 0 -> 64 -> 128 -> 255 -> 0 (botão físico)
};

struct Comando {
  Atuador  alvo    = Atuador::Led;
  TipoCmd  tipo    = TipoCmd::Definir;
  int16_t  valor   = 0;
  uint32_t carimbo = 0;  // millis() de quando o comando nasceu (antes de entrar na fila)
};

struct Estado {
  uint8_t  led    = 0;      // duty PWM 0-255
  bool     buzzer = false;
  bool     rele   = false;
  uint32_t versao = 0;      // +1 a cada mudança efetiva (serve de ETag/sequência)

  // Metadados por atuador (índice = (uint8_t)Atuador)
  Origem   origem[NUM_ATUADORES]      = {Origem::Sistema, Origem::Sistema, Origem::Sistema};
  uint32_t carimbo[NUM_ATUADORES]     = {0, 0, 0};
  bool     temCarimbo[NUM_ATUADORES]  = {false, false, false};

  uint8_t  ultimoBrilho   = 255;  // usado pelo "Alternar" do LED
  uint32_t buzzerLigadoEm = 0;
};

enum class StatusCmd : uint8_t {
  Aplicado,             // estado mudou
  SemMudanca,           // comando válido, mas o valor já era esse (não notifica)
  BloqueadoPrioridade,  // botão físico mexeu há pouco: remoto espera a trava local
  Obsoleto,             // carimbo mais antigo que o último aplicado no atuador
  Invalido              // tipo/valor não faz sentido para o atuador
};

struct Resultado {
  StatusCmd status  = StatusCmd::Invalido;
  uint8_t   mascara = 0;  // atuadores que mudaram (bitAtuador)
};

struct ConfigCentral {
  uint32_t travaLocalMs = 3000;   // janela em que o botão físico vence BLE/REST
  uint32_t buzzerMaxMs  = 30000;  // segurança: buzzer desliga sozinho
  uint8_t  passoLed     = 32;
};

class Central {
 public:
  explicit Central(const ConfigCentral& cfg = ConfigCentral());

  // ÚNICO ponto de escrita do estado.
  // Regras (nesta ordem):
  //  1. valida tipo/valor para o atuador            -> Invalido
  //  2. carimbo < último aplicado no atuador         -> Obsoleto   (último-vence pelo tempo)
  //  3. origem remota (BLE/REST) dentro da trava de
  //     um comando de Botao no mesmo atuador         -> BloqueadoPrioridade
  //  4. calcula o novo valor; igual ao atual          -> SemMudanca
  //  5. senão aplica, versao++                        -> Aplicado (+ máscara)
  // Sistema ignora a trava (timeouts de segurança sempre passam).
  Resultado aplicaComando(Origem origem, const Comando& cmd);

  // Chame periodicamente no loop. Desliga o buzzer após buzzerMaxMs.
  // Retorna a máscara do que mudou (0 = nada).
  uint8_t verificaTimeouts(uint32_t agora);

  const Estado& estado() const { return e_; }
  const ConfigCentral& config() const { return cfg_; }

 private:
  ConfigCentral cfg_;
  Estado        e_;
};

const char* nomeOrigem(Origem o);
const char* nomeAtuador(Atuador a);
const char* nomeStatus(StatusCmd s);

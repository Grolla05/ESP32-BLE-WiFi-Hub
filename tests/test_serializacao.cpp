// Serialização do estado + fluxo completo das 3 entradas (simulando a fila do firmware).
#include <string.h>
#include "unity.h"
#include "comando_parser.h"
#include "estado.h"
#include "serializacao.h"

void setUp() {}
void tearDown() {}

static Comando cmd(Atuador a, TipoCmd t, int16_t v, uint32_t carimbo) {
  Comando c;
  c.alvo = a;
  c.tipo = t;
  c.valor = v;
  c.carimbo = carimbo;
  return c;
}

void test_json_estado_inicial() {
  Estado e;
  char buf[256];
  size_t n = estadoParaJson(e, buf, sizeof buf);
  TEST_ASSERT_EQUAL_size_t(strlen(buf), n);
  TEST_ASSERT_EQUAL_STRING(
      "{\"led\":0,\"led_pct\":0,\"buzzer\":false,\"rele\":false,\"versao\":0,"
      "\"origem\":{\"led\":\"sistema\",\"buzzer\":\"sistema\",\"rele\":\"sistema\"}}",
      buf);
}

void test_json_reflete_origem_e_versao() {
  Central c;
  c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Definir, 128, 1));
  c.aplicaComando(Origem::Botao, cmd(Atuador::Rele, TipoCmd::Alternar, 0, 2));
  char buf[256];
  estadoParaJson(c.estado(), buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING(
      "{\"led\":128,\"led_pct\":50,\"buzzer\":false,\"rele\":true,\"versao\":2,"
      "\"origem\":{\"led\":\"ble\",\"buzzer\":\"sistema\",\"rele\":\"botao\"}}",
      buf);
}

void test_json_buffer_pequeno_retorna_0() {
  Estado e;
  char buf[20];
  TEST_ASSERT_EQUAL_size_t(0, estadoParaJson(e, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("", buf);
  TEST_ASSERT_EQUAL_size_t(0, estadoParaJson(e, nullptr, 10));
}

void test_percentual_arredonda() {
  TEST_ASSERT_EQUAL_UINT8(0, ledPercentual(0));
  TEST_ASSERT_EQUAL_UINT8(25, ledPercentual(64));
  TEST_ASSERT_EQUAL_UINT8(50, ledPercentual(128));
  TEST_ASSERT_EQUAL_UINT8(100, ledPercentual(255));
}

void test_byte_ble_por_atuador() {
  Estado e;
  e.led = 77;
  e.rele = true;
  TEST_ASSERT_EQUAL_UINT8(77, estadoParaByte(e, Atuador::Led));
  TEST_ASSERT_EQUAL_UINT8(0, estadoParaByte(e, Atuador::Buzzer));
  TEST_ASSERT_EQUAL_UINT8(1, estadoParaByte(e, Atuador::Rele));
}

void test_resposta_post_com_resultados() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 255, 1));
  StatusCmd st[] = {StatusCmd::Aplicado, StatusCmd::BloqueadoPrioridade};
  char buf[320];
  size_t n = respostaPostJson(c.estado(), st, 2, buf, sizeof buf);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_size_t(strlen(buf), n);
  TEST_ASSERT_EQUAL_STRING_LEN("{\"resultados\":[\"aplicado\",\"bloqueado\"],\"estado\":{\"led\":255,",
                               buf, 59);
  TEST_ASSERT_EQUAL_CHAR('}', buf[n - 1]);
  TEST_ASSERT_EQUAL_CHAR('}', buf[n - 2]);
}

void test_resposta_post_buffer_pequeno() {
  Estado e;
  StatusCmd st[] = {StatusCmd::Aplicado};
  char buf[60];
  TEST_ASSERT_EQUAL_size_t(0, respostaPostJson(e, st, 1, buf, sizeof buf));
  TEST_ASSERT_EQUAL_STRING("", buf);
}

// O JSON do GET pode ser reenviado no POST: as chaves extras são ignoradas
// e o estado de destino é reproduzido numa central zerada.
void test_ida_e_volta_get_post() {
  Central a;
  a.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 99, 1));
  a.aplicaComando(Origem::Rest, cmd(Atuador::Buzzer, TipoCmd::Definir, 1, 2));
  a.aplicaComando(Origem::Rest, cmd(Atuador::Rele, TipoCmd::Definir, 1, 3));
  char buf[256];
  size_t n = estadoParaJson(a.estado(), buf, sizeof buf);

  Comando cs[MAX_COMANDOS_JSON];
  int k = parseComandoJson(buf, n, cs, MAX_COMANDOS_JSON);
  TEST_ASSERT_EQUAL_INT(3, k);
  Central b;
  for (int i = 0; i < k; i++) b.aplicaComando(Origem::Rest, cs[i]);
  TEST_ASSERT_EQUAL_UINT8(99, b.estado().led);
  TEST_ASSERT_TRUE(b.estado().buzzer);
  TEST_ASSERT_TRUE(b.estado().rele);
}

// Simula a fila do firmware: itens de origens diferentes, consumidos em ordem FIFO.
struct Item {
  Origem origem;
  Comando cmd;
};

void test_tres_entradas_pela_fila() {
  Central c;
  Item fila[4];
  int n = 0;
  uint32_t t = 1000;

  // botão físico: ciclar LED
  fila[n++] = {Origem::Botao, cmd(Atuador::Led, TipoCmd::Ciclar, 0, t)};
  // BLE: write 0x02 no relé (alterna)
  const uint8_t b[] = {2};
  Comando cb;
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Rele, b, 1, cb));
  cb.carimbo = t + 10;
  fila[n++] = {Origem::Ble, cb};
  // REST: tenta apagar o LED logo após o botão -> deve ser bloqueado
  Comando cr[3];
  const char* corpo = "{\"led\":0,\"buzzer\":true}";
  int k = parseComandoJson(corpo, strlen(corpo), cr, 3);
  TEST_ASSERT_EQUAL_INT(2, k);
  for (int i = 0; i < k; i++) {
    cr[i].carimbo = t + 20;
    fila[n++] = {Origem::Rest, cr[i]};
  }

  uint8_t mascara = 0;
  StatusCmd st[4];
  for (int i = 0; i < n; i++) {
    Resultado r = c.aplicaComando(fila[i].origem, fila[i].cmd);
    st[i] = r.status;
    mascara |= r.mascara;
  }
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, st[0]);
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, st[1]);
  TEST_ASSERT_EQUAL(StatusCmd::BloqueadoPrioridade, st[2]);
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, st[3]);
  TEST_ASSERT_EQUAL_UINT8(MASCARA_TODOS, mascara);  // os 3 atuadores notificam

  TEST_ASSERT_EQUAL_UINT8(64, c.estado().led);
  TEST_ASSERT_TRUE(c.estado().rele);
  TEST_ASSERT_TRUE(c.estado().buzzer);
  TEST_ASSERT_EQUAL_UINT32(3, c.estado().versao);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_json_estado_inicial);
  RUN_TEST(test_json_reflete_origem_e_versao);
  RUN_TEST(test_json_buffer_pequeno_retorna_0);
  RUN_TEST(test_percentual_arredonda);
  RUN_TEST(test_byte_ble_por_atuador);
  RUN_TEST(test_resposta_post_com_resultados);
  RUN_TEST(test_resposta_post_buffer_pequeno);
  RUN_TEST(test_ida_e_volta_get_post);
  RUN_TEST(test_tres_entradas_pela_fila);
  return UNITY_END();
}

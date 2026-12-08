// Parser de comandos: texto, JSON do REST e bytes do BLE.
#include <string.h>
#include "unity.h"
#include "comando_parser.h"

void setUp() {}
void tearDown() {}

static int json(const char* s, Comando* out, int max = MAX_COMANDOS_JSON) {
  return parseComandoJson(s, strlen(s), out, max);
}

// ---- alvo / ação ----
void test_alvo_aceita_variacoes() {
  Atuador a;
  TEST_ASSERT_TRUE(parseAlvo("LED", a));
  TEST_ASSERT_EQUAL(Atuador::Led, a);
  TEST_ASSERT_TRUE(parseAlvo(" buzzer ", a));
  TEST_ASSERT_EQUAL(Atuador::Buzzer, a);
  TEST_ASSERT_TRUE(parseAlvo("rel\xc3\xa9", a));
  TEST_ASSERT_EQUAL(Atuador::Rele, a);
  TEST_ASSERT_TRUE(parseAlvo("relay", a));
  TEST_ASSERT_FALSE(parseAlvo("motor", a));
  TEST_ASSERT_FALSE(parseAlvo("", a));
  TEST_ASSERT_FALSE(parseAlvo(nullptr, a));
}

void test_acao_numero_led() {
  Comando c;
  TEST_ASSERT_TRUE(parseAcao(Atuador::Led, "128", c));
  TEST_ASSERT_EQUAL(TipoCmd::Definir, c.tipo);
  TEST_ASSERT_EQUAL_INT16(128, c.valor);
  TEST_ASSERT_FALSE(parseAcao(Atuador::Led, "256", c));
  TEST_ASSERT_FALSE(parseAcao(Atuador::Led, "-3", c));
  TEST_ASSERT_FALSE(parseAcao(Atuador::Led, "12a", c));
}

void test_acao_on_off_led_vira_255_e_0() {
  Comando c;
  TEST_ASSERT_TRUE(parseAcao(Atuador::Led, "ON", c));
  TEST_ASSERT_EQUAL_INT16(255, c.valor);
  TEST_ASSERT_TRUE(parseAcao(Atuador::Led, "desliga", c));
  TEST_ASSERT_EQUAL_INT16(0, c.valor);
}

void test_acao_on_off_rele_vira_1_e_0() {
  Comando c;
  TEST_ASSERT_TRUE(parseAcao(Atuador::Rele, "liga", c));
  TEST_ASSERT_EQUAL_INT16(1, c.valor);
  TEST_ASSERT_TRUE(parseAcao(Atuador::Rele, "off", c));
  TEST_ASSERT_EQUAL_INT16(0, c.valor);
  TEST_ASSERT_FALSE(parseAcao(Atuador::Rele, "2", c));
}

void test_acao_toggle_e_incrementos() {
  Comando c;
  TEST_ASSERT_TRUE(parseAcao(Atuador::Buzzer, "toggle", c));
  TEST_ASSERT_EQUAL(TipoCmd::Alternar, c.tipo);
  TEST_ASSERT_TRUE(parseAcao(Atuador::Led, "+", c));
  TEST_ASSERT_EQUAL(TipoCmd::Incrementar, c.tipo);
  TEST_ASSERT_TRUE(parseAcao(Atuador::Led, "-", c));
  TEST_ASSERT_EQUAL(TipoCmd::Decrementar, c.tipo);
  TEST_ASSERT_TRUE(parseAcao(Atuador::Led, "ciclar", c));
  TEST_ASSERT_EQUAL(TipoCmd::Ciclar, c.tipo);
  TEST_ASSERT_FALSE(parseAcao(Atuador::Rele, "+", c));
  TEST_ASSERT_FALSE(parseAcao(Atuador::Led, "pisca", c));
}

// ---- texto ----
void test_texto_com_espaco() {
  Comando c;
  TEST_ASSERT_TRUE(parseComandoTexto("led 64", c));
  TEST_ASSERT_EQUAL(Atuador::Led, c.alvo);
  TEST_ASSERT_EQUAL_INT16(64, c.valor);
}

void test_texto_com_igual_e_espacos() {
  Comando c;
  TEST_ASSERT_TRUE(parseComandoTexto("  rele = toggle\r\n", c));
  TEST_ASSERT_EQUAL(Atuador::Rele, c.alvo);
  TEST_ASSERT_EQUAL(TipoCmd::Alternar, c.tipo);
}

void test_texto_invalido() {
  Comando c;
  TEST_ASSERT_FALSE(parseComandoTexto("led", c));
  TEST_ASSERT_FALSE(parseComandoTexto("motor on", c));
  TEST_ASSERT_FALSE(parseComandoTexto("led=", c));
  TEST_ASSERT_FALSE(parseComandoTexto("", c));
  TEST_ASSERT_FALSE(parseComandoTexto(nullptr, c));
}

// ---- JSON (REST) ----
void test_json_um_campo() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(1, json("{\"led\":128}", c));
  TEST_ASSERT_EQUAL(Atuador::Led, c[0].alvo);
  TEST_ASSERT_EQUAL_INT16(128, c[0].valor);
}

void test_json_varios_campos_na_ordem_led_buzzer_rele() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(3, json("{\"rele\":\"toggle\",\"buzzer\":true,\"led\":\"+\"}", c));
  TEST_ASSERT_EQUAL(Atuador::Led, c[0].alvo);
  TEST_ASSERT_EQUAL(TipoCmd::Incrementar, c[0].tipo);
  TEST_ASSERT_EQUAL(Atuador::Buzzer, c[1].alvo);
  TEST_ASSERT_EQUAL_INT16(1, c[1].valor);
  TEST_ASSERT_EQUAL(Atuador::Rele, c[2].alvo);
  TEST_ASSERT_EQUAL(TipoCmd::Alternar, c[2].tipo);
}

void test_json_bool_no_led() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(1, json("{\"led\":true}", c));
  TEST_ASSERT_EQUAL_INT16(255, c[0].valor);
}

void test_json_numero_no_rele() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(1, json("{\"rele\":0}", c));
  TEST_ASSERT_EQUAL_INT16(0, c[0].valor);
  TEST_ASSERT_EQUAL_INT(0, json("{\"rele\":5}", c));
}

void test_json_campo_cmd_texto() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(1, json("{\"cmd\":\"buzzer off\"}", c));
  TEST_ASSERT_EQUAL(Atuador::Buzzer, c[0].alvo);
  TEST_ASSERT_EQUAL_INT16(0, c[0].valor);
  TEST_ASSERT_EQUAL_INT(0, json("{\"cmd\":42}", c));
}

void test_json_ignora_chaves_desconhecidas() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(1, json("{\"led\":10,\"versao\":7,\"led_pct\":4,\"origem\":{}}", c));
}

void test_json_valor_invalido_rejeita_tudo() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(0, json("{\"led\":300,\"rele\":1}", c));
  TEST_ASSERT_EQUAL_INT(0, json("{\"led\":1.5}", c));
  TEST_ASSERT_EQUAL_INT(0, json("{\"led\":-1}", c));
  TEST_ASSERT_EQUAL_INT(0, json("{\"buzzer\":null}", c) );
  TEST_ASSERT_EQUAL_INT(0, json("{\"rele\":[1]}", c));
}

void test_json_malformado_ou_sem_alvo() {
  Comando c[3];
  TEST_ASSERT_EQUAL_INT(0, json("{\"led\":", c));
  TEST_ASSERT_EQUAL_INT(0, json("[1,2]", c));
  TEST_ASSERT_EQUAL_INT(0, json("{}", c));
  TEST_ASSERT_EQUAL_INT(0, json("{\"motor\":1}", c));
  TEST_ASSERT_EQUAL_INT(0, parseComandoJson("", 0, c, 3));
}

void test_json_respeita_max() {
  Comando c[1];
  TEST_ASSERT_EQUAL_INT(0, json("{\"led\":1,\"rele\":1}", c, 1));
  TEST_ASSERT_EQUAL_INT(1, json("{\"rele\":1}", c, 1));
}

void test_json_usa_len_e_nao_strlen() {
  Comando c[3];
  const char* corpo = "{\"led\":12}lixo-depois";
  TEST_ASSERT_EQUAL_INT(1, parseComandoJson(corpo, 10, c, 3));
  TEST_ASSERT_EQUAL_INT16(12, c[0].valor);
}

// ---- BLE ----
void test_ble_led_byte_e_brilho() {
  Comando c;
  const uint8_t b[] = {200};
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Led, b, 1, c));
  TEST_ASSERT_EQUAL(TipoCmd::Definir, c.tipo);
  TEST_ASSERT_EQUAL_INT16(200, c.valor);
}

void test_ble_led_byte_2_e_brilho_nao_toggle() {
  Comando c;
  const uint8_t b[] = {2};
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Led, b, 1, c));
  TEST_ASSERT_EQUAL(TipoCmd::Definir, c.tipo);
  TEST_ASSERT_EQUAL_INT16(2, c.valor);
}

void test_ble_rele_0_1_2() {
  Comando c;
  uint8_t b[] = {1};
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Rele, b, 1, c));
  TEST_ASSERT_EQUAL_INT16(1, c.valor);
  b[0] = 0;
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Rele, b, 1, c));
  TEST_ASSERT_EQUAL_INT16(0, c.valor);
  b[0] = 2;
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Rele, b, 1, c));
  TEST_ASSERT_EQUAL(TipoCmd::Alternar, c.tipo);
  b[0] = 3;
  TEST_ASSERT_FALSE(parseComandoBle(Atuador::Rele, b, 1, c));
}

void test_ble_texto() {
  Comando c;
  const char* t = "toggle";
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Buzzer, (const uint8_t*)t, strlen(t), c));
  TEST_ASSERT_EQUAL(TipoCmd::Alternar, c.tipo);
  const char* n = "128";
  TEST_ASSERT_TRUE(parseComandoBle(Atuador::Led, (const uint8_t*)n, 3, c));
  TEST_ASSERT_EQUAL_INT16(128, c.valor);
}

void test_ble_vazio_ou_grande_demais() {
  Comando c;
  const uint8_t b[32] = {0};
  TEST_ASSERT_FALSE(parseComandoBle(Atuador::Led, b, 0, c));
  TEST_ASSERT_FALSE(parseComandoBle(Atuador::Led, nullptr, 1, c));
  TEST_ASSERT_FALSE(parseComandoBle(Atuador::Led, b, sizeof b, c));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_alvo_aceita_variacoes);
  RUN_TEST(test_acao_numero_led);
  RUN_TEST(test_acao_on_off_led_vira_255_e_0);
  RUN_TEST(test_acao_on_off_rele_vira_1_e_0);
  RUN_TEST(test_acao_toggle_e_incrementos);
  RUN_TEST(test_texto_com_espaco);
  RUN_TEST(test_texto_com_igual_e_espacos);
  RUN_TEST(test_texto_invalido);
  RUN_TEST(test_json_um_campo);
  RUN_TEST(test_json_varios_campos_na_ordem_led_buzzer_rele);
  RUN_TEST(test_json_bool_no_led);
  RUN_TEST(test_json_numero_no_rele);
  RUN_TEST(test_json_campo_cmd_texto);
  RUN_TEST(test_json_ignora_chaves_desconhecidas);
  RUN_TEST(test_json_valor_invalido_rejeita_tudo);
  RUN_TEST(test_json_malformado_ou_sem_alvo);
  RUN_TEST(test_json_respeita_max);
  RUN_TEST(test_json_usa_len_e_nao_strlen);
  RUN_TEST(test_ble_led_byte_e_brilho);
  RUN_TEST(test_ble_led_byte_2_e_brilho_nao_toggle);
  RUN_TEST(test_ble_rele_0_1_2);
  RUN_TEST(test_ble_texto);
  RUN_TEST(test_ble_vazio_ou_grande_demais);
  return UNITY_END();
}

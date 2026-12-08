// Estado central: aplicaComando(origem, cmd), prioridade do botão, último-vence, timeouts.
#include "unity.h"
#include "estado.h"

static Comando cmd(Atuador a, TipoCmd t, int16_t v, uint32_t carimbo) {
  Comando c;
  c.alvo = a;
  c.tipo = t;
  c.valor = v;
  c.carimbo = carimbo;
  return c;
}

void setUp() {}
void tearDown() {}

void test_estado_inicial_tudo_desligado() {
  Central c;
  TEST_ASSERT_EQUAL_UINT8(0, c.estado().led);
  TEST_ASSERT_FALSE(c.estado().buzzer);
  TEST_ASSERT_FALSE(c.estado().rele);
  TEST_ASSERT_EQUAL_UINT32(0, c.estado().versao);
}

void test_definir_led_aplica_e_marca_origem() {
  Central c;
  Resultado r = c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 128, 100));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, r.status);
  TEST_ASSERT_EQUAL_UINT8(bitAtuador(Atuador::Led), r.mascara);
  TEST_ASSERT_EQUAL_UINT8(128, c.estado().led);
  TEST_ASSERT_EQUAL(Origem::Rest, c.estado().origem[0]);
  TEST_ASSERT_EQUAL_UINT32(1, c.estado().versao);
}

void test_mesmo_valor_nao_muda_versao() {
  Central c;
  c.aplicaComando(Origem::Ble, cmd(Atuador::Rele, TipoCmd::Definir, 1, 10));
  Resultado r = c.aplicaComando(Origem::Ble, cmd(Atuador::Rele, TipoCmd::Definir, 1, 20));
  TEST_ASSERT_EQUAL(StatusCmd::SemMudanca, r.status);
  TEST_ASSERT_EQUAL_UINT8(0, r.mascara);
  TEST_ASSERT_EQUAL_UINT32(1, c.estado().versao);
}

void test_led_fora_da_faixa_invalido() {
  Central c;
  TEST_ASSERT_EQUAL(StatusCmd::Invalido,
                    c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 256, 1)).status);
  TEST_ASSERT_EQUAL(StatusCmd::Invalido,
                    c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, -1, 1)).status);
  TEST_ASSERT_EQUAL_UINT32(0, c.estado().versao);
}

void test_buzzer_so_aceita_0_ou_1() {
  Central c;
  TEST_ASSERT_EQUAL(StatusCmd::Invalido,
                    c.aplicaComando(Origem::Ble, cmd(Atuador::Buzzer, TipoCmd::Definir, 2, 1)).status);
}

void test_incrementar_em_rele_invalido() {
  Central c;
  TEST_ASSERT_EQUAL(StatusCmd::Invalido,
                    c.aplicaComando(Origem::Ble, cmd(Atuador::Rele, TipoCmd::Incrementar, 0, 1)).status);
  TEST_ASSERT_EQUAL(StatusCmd::Invalido,
                    c.aplicaComando(Origem::Ble, cmd(Atuador::Buzzer, TipoCmd::Ciclar, 0, 1)).status);
}

void test_alternar_rele() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Rele, TipoCmd::Alternar, 0, 1));
  TEST_ASSERT_TRUE(c.estado().rele);
  c.aplicaComando(Origem::Rest, cmd(Atuador::Rele, TipoCmd::Alternar, 0, 2));
  TEST_ASSERT_FALSE(c.estado().rele);
}

void test_alternar_led_lembra_ultimo_brilho() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 90, 1));
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Alternar, 0, 2));
  TEST_ASSERT_EQUAL_UINT8(0, c.estado().led);
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Alternar, 0, 3));
  TEST_ASSERT_EQUAL_UINT8(90, c.estado().led);
}

void test_alternar_led_do_zero_vai_para_255() {
  Central c;
  c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Alternar, 0, 1));
  TEST_ASSERT_EQUAL_UINT8(255, c.estado().led);
}

void test_incrementar_satura_em_255() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 240, 1));
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Incrementar, 0, 2));
  TEST_ASSERT_EQUAL_UINT8(255, c.estado().led);
  TEST_ASSERT_EQUAL(StatusCmd::SemMudanca,
                    c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Incrementar, 0, 3)).status);
}

void test_decrementar_satura_em_0() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 20, 1));
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Decrementar, 0, 2));
  TEST_ASSERT_EQUAL_UINT8(0, c.estado().led);
}

void test_ciclar_percorre_niveis() {
  Central c;
  const uint8_t esperado[] = {64, 128, 255, 0, 64};
  for (uint32_t i = 0; i < 5; i++) {
    c.aplicaComando(Origem::Botao, cmd(Atuador::Led, TipoCmd::Ciclar, 0, 10 * i + 1));
    TEST_ASSERT_EQUAL_UINT8(esperado[i], c.estado().led);
  }
}

void test_ciclar_de_valor_intermediario_sobe_para_proximo_nivel() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 100, 1));
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Ciclar, 0, 2));
  TEST_ASSERT_EQUAL_UINT8(128, c.estado().led);
}

void test_botao_bloqueia_remoto_durante_trava() {
  ConfigCentral cfg;
  cfg.travaLocalMs = 3000;
  Central c(cfg);
  c.aplicaComando(Origem::Botao, cmd(Atuador::Rele, TipoCmd::Alternar, 0, 1000));
  Resultado r = c.aplicaComando(Origem::Ble, cmd(Atuador::Rele, TipoCmd::Definir, 0, 2500));
  TEST_ASSERT_EQUAL(StatusCmd::BloqueadoPrioridade, r.status);
  TEST_ASSERT_TRUE(c.estado().rele);
  r = c.aplicaComando(Origem::Rest, cmd(Atuador::Rele, TipoCmd::Definir, 0, 3999));
  TEST_ASSERT_EQUAL(StatusCmd::BloqueadoPrioridade, r.status);
}

void test_remoto_volta_a_valer_apos_trava() {
  Central c;  // trava padrão 3000 ms
  c.aplicaComando(Origem::Botao, cmd(Atuador::Rele, TipoCmd::Alternar, 0, 1000));
  Resultado r = c.aplicaComando(Origem::Rest, cmd(Atuador::Rele, TipoCmd::Definir, 0, 4000));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, r.status);
  TEST_ASSERT_FALSE(c.estado().rele);
}

void test_trava_e_por_atuador() {
  Central c;
  c.aplicaComando(Origem::Botao, cmd(Atuador::Rele, TipoCmd::Alternar, 0, 1000));
  Resultado r = c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Definir, 50, 1100));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, r.status);
}

void test_botao_sobre_botao_nao_trava() {
  Central c;
  c.aplicaComando(Origem::Botao, cmd(Atuador::Buzzer, TipoCmd::Alternar, 0, 1000));
  Resultado r = c.aplicaComando(Origem::Botao, cmd(Atuador::Buzzer, TipoCmd::Alternar, 0, 1200));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, r.status);
  TEST_ASSERT_FALSE(c.estado().buzzer);
}

void test_sistema_ignora_trava_do_botao() {
  Central c;
  c.aplicaComando(Origem::Botao, cmd(Atuador::Buzzer, TipoCmd::Definir, 1, 1000));
  Resultado r = c.aplicaComando(Origem::Sistema, cmd(Atuador::Buzzer, TipoCmd::Definir, 0, 1100));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, r.status);
}

void test_remoto_nao_trava_remoto_ultimo_vence() {
  Central c;
  c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Definir, 10, 100));
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 200, 101));
  TEST_ASSERT_EQUAL_UINT8(200, c.estado().led);
  TEST_ASSERT_EQUAL(Origem::Rest, c.estado().origem[0]);
}

void test_comando_atrasado_na_fila_e_obsoleto() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 200, 500));
  // um write BLE carimbado antes (t=400) só foi consumido agora: não pode desfazer o mais novo
  Resultado r = c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Definir, 10, 400));
  TEST_ASSERT_EQUAL(StatusCmd::Obsoleto, r.status);
  TEST_ASSERT_EQUAL_UINT8(200, c.estado().led);
}

void test_mesmo_carimbo_nao_e_obsoleto() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 200, 500));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado,
                    c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Definir, 7, 500)).status);
}

void test_obsoleto_tem_precedencia_sobre_trava() {
  Central c;
  c.aplicaComando(Origem::Botao, cmd(Atuador::Rele, TipoCmd::Definir, 1, 1000));
  TEST_ASSERT_EQUAL(StatusCmd::Obsoleto,
                    c.aplicaComando(Origem::Ble, cmd(Atuador::Rele, TipoCmd::Definir, 0, 900)).status);
}

void test_carimbo_atravessa_estouro_do_millis() {
  Central c;
  c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 10, 0xFFFFFF00u));
  Resultado r = c.aplicaComando(Origem::Rest, cmd(Atuador::Led, TipoCmd::Definir, 20, 0x00000010u));
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado, r.status);
  TEST_ASSERT_EQUAL_UINT8(20, c.estado().led);
}

void test_primeiro_comando_com_millis_alto_nao_e_obsoleto() {
  Central c;  // carimbo inicial 0 não conta como "aplicado"
  TEST_ASSERT_EQUAL(StatusCmd::Aplicado,
                    c.aplicaComando(Origem::Ble, cmd(Atuador::Led, TipoCmd::Definir, 1, 0x90000000u)).status);
}

void test_trava_atravessa_estouro_do_millis() {
  Central c;
  c.aplicaComando(Origem::Botao, cmd(Atuador::Rele, TipoCmd::Definir, 1, 0xFFFFFFF0u));
  TEST_ASSERT_EQUAL(StatusCmd::BloqueadoPrioridade,
                    c.aplicaComando(Origem::Rest, cmd(Atuador::Rele, TipoCmd::Definir, 0, 100)).status);
}

void test_buzzer_desliga_sozinho_no_timeout() {
  ConfigCentral cfg;
  cfg.buzzerMaxMs = 5000;
  Central c(cfg);
  c.aplicaComando(Origem::Ble, cmd(Atuador::Buzzer, TipoCmd::Definir, 1, 1000));
  TEST_ASSERT_EQUAL_UINT8(0, c.verificaTimeouts(5999));
  TEST_ASSERT_TRUE(c.estado().buzzer);
  TEST_ASSERT_EQUAL_UINT8(bitAtuador(Atuador::Buzzer), c.verificaTimeouts(6000));
  TEST_ASSERT_FALSE(c.estado().buzzer);
  TEST_ASSERT_EQUAL(Origem::Sistema, c.estado().origem[1]);
  TEST_ASSERT_EQUAL_UINT8(0, c.verificaTimeouts(9000));
}

void test_timeout_desligado_quando_zero() {
  ConfigCentral cfg;
  cfg.buzzerMaxMs = 0;
  Central c(cfg);
  c.aplicaComando(Origem::Ble, cmd(Atuador::Buzzer, TipoCmd::Definir, 1, 1));
  TEST_ASSERT_EQUAL_UINT8(0, c.verificaTimeouts(100000));
  TEST_ASSERT_TRUE(c.estado().buzzer);
}

void test_nomes() {
  TEST_ASSERT_EQUAL_STRING("botao", nomeOrigem(Origem::Botao));
  TEST_ASSERT_EQUAL_STRING("ble", nomeOrigem(Origem::Ble));
  TEST_ASSERT_EQUAL_STRING("rest", nomeOrigem(Origem::Rest));
  TEST_ASSERT_EQUAL_STRING("sistema", nomeOrigem(Origem::Sistema));
  TEST_ASSERT_EQUAL_STRING("rele", nomeAtuador(Atuador::Rele));
  TEST_ASSERT_EQUAL_STRING("bloqueado", nomeStatus(StatusCmd::BloqueadoPrioridade));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_estado_inicial_tudo_desligado);
  RUN_TEST(test_definir_led_aplica_e_marca_origem);
  RUN_TEST(test_mesmo_valor_nao_muda_versao);
  RUN_TEST(test_led_fora_da_faixa_invalido);
  RUN_TEST(test_buzzer_so_aceita_0_ou_1);
  RUN_TEST(test_incrementar_em_rele_invalido);
  RUN_TEST(test_alternar_rele);
  RUN_TEST(test_alternar_led_lembra_ultimo_brilho);
  RUN_TEST(test_alternar_led_do_zero_vai_para_255);
  RUN_TEST(test_incrementar_satura_em_255);
  RUN_TEST(test_decrementar_satura_em_0);
  RUN_TEST(test_ciclar_percorre_niveis);
  RUN_TEST(test_ciclar_de_valor_intermediario_sobe_para_proximo_nivel);
  RUN_TEST(test_botao_bloqueia_remoto_durante_trava);
  RUN_TEST(test_remoto_volta_a_valer_apos_trava);
  RUN_TEST(test_trava_e_por_atuador);
  RUN_TEST(test_botao_sobre_botao_nao_trava);
  RUN_TEST(test_sistema_ignora_trava_do_botao);
  RUN_TEST(test_remoto_nao_trava_remoto_ultimo_vence);
  RUN_TEST(test_comando_atrasado_na_fila_e_obsoleto);
  RUN_TEST(test_mesmo_carimbo_nao_e_obsoleto);
  RUN_TEST(test_obsoleto_tem_precedencia_sobre_trava);
  RUN_TEST(test_carimbo_atravessa_estouro_do_millis);
  RUN_TEST(test_primeiro_comando_com_millis_alto_nao_e_obsoleto);
  RUN_TEST(test_trava_atravessa_estouro_do_millis);
  RUN_TEST(test_buzzer_desliga_sozinho_no_timeout);
  RUN_TEST(test_timeout_desligado_quando_zero);
  RUN_TEST(test_nomes);
  return UNITY_END();
}

// Teste do filtro do toque resistivo no PC, sem hardware.
//
//   cd preview && make -f test_touch.mk

#include <cstdio>

#include "touch_filter.h"

static int g_fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { g_fail++; printf("  FALHOU: " __VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    printf("== o toque comeca na coordenada assentada ==\n");
    {
        touch_filter_t f = {};
        CHECK(!touch_filter_step(&f, true, 310, 10), "primeira amostra ainda nao vale");
        CHECK(touch_filter_step(&f, true, 160, 120), "segunda seguida vale");
        CHECK(f.x == 160 && f.y == 120, "usa a segunda amostra, nao a primeira: %d,%d", f.x, f.y);
    }

    printf("== queda de pressao no meio do toque ==\n");
    {
        touch_filter_t f = {};
        touch_filter_step(&f, true, 100, 100);
        touch_filter_step(&f, true, 100, 100);
        for (int i = 0; i < TOUCH_RELEASE_READS - 1; i++)
            CHECK(touch_filter_step(&f, false, 0, 0), "queda curta nao solta o toque");
        CHECK(f.x == 100 && f.y == 100, "sem pressao nao ha coordenada: mantem a ultima");
        CHECK(touch_filter_step(&f, true, 105, 100) && f.x == 105, "o mesmo toque continua");
        for (int i = 0; i < TOUCH_RELEASE_READS - 1; i++) touch_filter_step(&f, false, 0, 0);
        CHECK(!touch_filter_step(&f, false, 0, 0), "soltou de verdade");
    }

    printf("== ruido isolado nao vira toque ==\n");
    {
        touch_filter_t f = {};
        for (int i = 0; i < 5; i++) {
            CHECK(!touch_filter_step(&f, true, 5, 5), "um pulso sozinho nao vale");
            CHECK(!touch_filter_step(&f, false, 0, 0), "sem pressao, nada");
        }
    }

    printf("== toque novo depois de soltar ==\n");
    {
        touch_filter_t f = {};
        touch_filter_step(&f, true, 10, 10);
        touch_filter_step(&f, true, 10, 10);
        for (int i = 0; i < TOUCH_RELEASE_READS; i++) touch_filter_step(&f, false, 0, 0);
        CHECK(!f.pressed, "solto");
        CHECK(!touch_filter_step(&f, true, 300, 200), "de novo precisa de duas leituras");
        CHECK(touch_filter_step(&f, true, 300, 200) && f.x == 300, "toque novo");
    }

    printf(g_fail == 0 ? "\nTODOS OS TESTES PASSARAM\n" : "\n%d FALHA(S)\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}

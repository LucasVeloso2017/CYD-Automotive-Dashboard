#ifndef VEHICLE_DATA_H
#define VEHICLE_DATA_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float lambda;
    float water_temp_c;
    float battery_v;
    float boost_bar;
    float comb_pressure_bar;
    float iat_c;
    float oil_temp_c;
    float ethanol_pct;      /* PID 0x52; < 0 enquanto o carro nao publicou */
    /* Bits por grandeza (1 << vp_metric_t, vehicle_profile.h):
     *   avail  o carro publica (entrou no plano de polling da sessao);
     *   seen   ja chegou pelo menos uma leitura nesta sessao.
     * A tela mostra "--" sem `seen`: grandeza que o carro nao tem (o oleo no
     * up! TSI) ou que ainda nao veio nao aparece como zero. */
    uint16_t avail;
    uint16_t seen;
    bool  valid;
    volatile uint32_t data_rev;
} vehicle_gauge_data_t;

typedef struct {
    vehicle_gauge_data_t gauges;
} vehicle_data_t;

#ifdef __cplusplus
extern "C" {
#endif

extern vehicle_data_t vehicle;

#ifdef __cplusplus
}
#endif

#endif

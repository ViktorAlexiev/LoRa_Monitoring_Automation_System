// Заместител на esp_adc/adc_cali.h
#ifndef FAKE_ADC_CALI_H
#define FAKE_ADC_CALI_H

#include "esp_err.h"
#include "esp_adc/adc_oneshot.h"

typedef struct adc_cali_scheme_ctx_t *adc_cali_handle_t;
esp_err_t adc_cali_raw_to_voltage(adc_cali_handle_t h, int raw, int *voltage_mv);

#endif

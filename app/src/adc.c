
#include <zephyr/kernel.h>
#include <zephyr/drivers/adc.h>
#include <stm32_ll_adc.h>

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(adc, LOG_LEVEL_DBG);

#include "adc.h"

/* Vin voltage divider on the board */
#define VIN_DIV_HIGH_OHM	24000
#define VIN_DIV_LOW_OHM		1500

/* Factory calibration constants, addresses/values from the SoC devicetree.
 * The die_temp/vref nodes stay disabled: reading the channels directly is
 * smaller than building the stm32_temp/stm32_vref sensor drivers.
 */
#define TS_CAL1		(*(const uint16_t *)DT_PROP(DT_NODELABEL(die_temp), ts_cal1_addr))
#define TS_CAL2		(*(const uint16_t *)DT_PROP(DT_NODELABEL(die_temp), ts_cal2_addr))
#define TS_CAL1_TEMP	DT_PROP(DT_NODELABEL(die_temp), ts_cal1_temp)
#define TS_CAL2_TEMP	DT_PROP(DT_NODELABEL(die_temp), ts_cal2_temp)
#define TS_CAL_VREF_MV	DT_PROP(DT_NODELABEL(die_temp), ts_cal_vrefanalog)
#define VREFINT_CAL	(*(const uint16_t *)DT_PROP(DT_NODELABEL(vref), vrefint_cal_addr))
#define VREFINT_CAL_MV	DT_PROP(DT_NODELABEL(vref), vrefint_cal_mv)

uint16_t adc_vin_v;
uint16_t adc_3v3_v;
uint16_t adc_temp_int;

enum { ADC_IDX_VIN, ADC_IDX_DIE_TEMP, ADC_IDX_VREFINT, ADC_IDX_COUNT };

static const struct adc_dt_spec adc_chans[ADC_IDX_COUNT] = {
	ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0),
	ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 1),
	ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 2),
};

int init_adc(void)
{
	int ret;

	for (size_t i = 0; i < ADC_IDX_COUNT; i++) {
		if (!adc_is_ready_dt(&adc_chans[i])) {
			LOG_ERR("ADC controller not ready");
			return -ENODEV;
		}
		ret = adc_channel_setup_dt(&adc_chans[i]);
		if (ret < 0) {
			LOG_ERR("Failed to setup ADC channel %u", i);
			return ret;
		}
	}

	/* The ADC driver does not manage the internal measurement paths;
	 * enable the temperature sensor and VREFINT permanently.
	 */
	LL_ADC_SetCommonPathInternalCh(__LL_ADC_COMMON_INSTANCE(ADC1),
			LL_ADC_PATH_INTERNAL_TEMPSENSOR | LL_ADC_PATH_INTERNAL_VREFINT);
	k_usleep(LL_ADC_DELAY_TEMPSENSOR_STAB_US);

	LOG_DBG("Successfully initialized");
	return 0;
}

static int read_channel(const struct adc_dt_spec *spec, uint16_t *raw)
{
	struct adc_sequence sequence = {
		.buffer = raw,
		.buffer_size = sizeof(*raw),
	};
	int ret;

	ret = adc_sequence_init_dt(spec, &sequence);
	if (ret < 0) {
		return ret;
	}

	return adc_read_dt(spec, &sequence);
}

int read_adc(void)
{
	uint16_t raw_vin, raw_temp, raw_vref;
	int32_t vdda_mv, val;
	int ret;

	ret = read_channel(&adc_chans[ADC_IDX_VREFINT], &raw_vref);
	if (ret < 0 || raw_vref == 0) {
		LOG_ERR("Failed to read VREFINT");
		return ret < 0 ? ret : -EIO;
	}

	/* Actual VDDA from the calibrated internal reference */
	vdda_mv = (int32_t)VREFINT_CAL_MV * VREFINT_CAL / raw_vref;
	adc_3v3_v = vdda_mv;

	ret = read_channel(&adc_chans[ADC_IDX_DIE_TEMP], &raw_temp);
	if (ret < 0) {
		LOG_ERR("Failed to read die temperature");
		return ret;
	}

	/* Rescale to the calibration VDDA, then interpolate between the
	 * two factory calibration points.
	 */
	val = (int32_t)raw_temp * vdda_mv / TS_CAL_VREF_MV;
	adc_temp_int = TS_CAL1_TEMP + (val - TS_CAL1) *
			(TS_CAL2_TEMP - TS_CAL1_TEMP) / (TS_CAL2 - TS_CAL1);

	ret = read_channel(&adc_chans[ADC_IDX_VIN], &raw_vin);
	if (ret < 0) {
		LOG_ERR("Failed to read Vin");
		return ret;
	}

	val = (int32_t)raw_vin * vdda_mv / 4095;
	adc_vin_v = val * (VIN_DIV_HIGH_OHM + VIN_DIV_LOW_OHM) / VIN_DIV_LOW_OHM;

	LOG_INF("Vin: %u mV, VDDA: %u mV, die temp: %u C",
			adc_vin_v, adc_3v3_v, adc_temp_int);

	return 0;
}

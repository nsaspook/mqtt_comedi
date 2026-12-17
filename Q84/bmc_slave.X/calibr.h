/** \file calibr.h
 * Calibration values for host for HV inputs and 200A current sensor
 *
 * return physical voltage units for channels 4 & 5
 */

#ifndef CALIBR_H
#define	CALIBR_H

#ifdef	__cplusplus
extern "C" {
#endif

#include <xc.h>

#include "vconfig.h"
#include "mcc_generated_files/crc.h"

#define TATE		0x42
#define EE_CHECKMARK	0x1957
#define  NORMAL  0
#define  REVERSE 1

#define DBVOLTAGE_TOO_LOW	10.0f
#define SOC_V_LOW		DBVOLTAGE_TOO_LOW+DBVOLTAGE_TOO_LOW

	static const float ADC_SCALE = 4096.0f;
	static const float HV_SCALE_OFFSET = 0.0f;

	/*
	 * if the board is not listed in the MUI cal table, then use this for cal values
	 * OPEN HOST
	 */
	static const float HV_SCALAR4 = 64.2500f; // defaults
	static const float HV_SCALAR5 = 64.2501f;
	static const float A200_0_ZERO = 2.5216f; // Battery sensor zero ADC value
	static const float A200_0_SCALAR = 133.05f; // Battery Amp scalar to +- 200A

	static const float MAX_12V_SYSTEMV = 17.0f; // max system volts for 12VDC systems

	enum EMETER_MODEL { // energy meter driver types
		EM540_M = 0, // E Meter jumpers high/high
		WEM30_M, // low/high
		PZEM_M, // low/low
		POWER_M, // high/low
	};

	struct ha_daq_calib_type {
		unsigned long long bmc_id;
		double offset4;
		double scaler4;
		double offset5;
		double scaler5;
		double A200_Z;
		double A200_S;
		bool done;
		uint8_t c_zero_cal : 1;
		uint8_t c_scale_cal : 1;
		uint8_t c_do_cal : 1;
		volatile enum EMETER_MODEL em_model;
		uint16_t checkmark;
		uint8_t crc; // must be last item in the structure
	};

	struct bmc_settings {
		double BENERGYV, BVOLTAGEV, BVFLOATV, PVENERGYV, PVVOLTAGEV, SOC_MODEV;
	};

	extern volatile struct spi_stat_type_ss spi_stat_ss;
	extern struct ha_daq_calib_type ha_daq_calib, r_cal;
	extern struct bmc_settings S;

	enum EMETER_MODEL set_calibration(unsigned long long);
	float phy_chan4(uint16_t);
	float phy_chan5(uint16_t);

	bool read_cal_data(void);
	uint8_t  write_cal_data(void);
	void update_cal_data(void);
	double Volts_to_SOC(const double);

#ifdef	__cplusplus
}
#endif

#endif	/* CALIBR_H */


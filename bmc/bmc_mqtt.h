
#ifndef BMC_MQTT_H
#define BMC_MQTT_H

#ifdef __cplusplus
extern "C" {
#endif
#define _DEFAULT_SOURCE

#include "bmc.h"
#include "daq.h"
#include <sys/socket.h>
#include <netdb.h>
#include <libconfig.h>
#include <inttypes.h>
#include "specials.h"

	/*
	 * configuration data for Home Assistant
	 */
#define BMC_MAXHOST      1024 // hosts buffer size

#define DBENERGY 3100.0f
#define DBVOLTAGE 12.6f
#define DBFLOAT  14.3f
#define DPVENERGY 300.0f
#define DPVVOLTAGE 12.6f
#define DSOC_MODE 2.0f

#define DBVOLTAGE_TOO_LOW 10.0f
#define SOC_V_LOW  DBVOLTAGE_TOO_LOW+DBVOLTAGE_TOO_LOW

	struct bmc_settings {
		double BENERGYV, BVOLTAGEV, BVFLOATV, PVENERGYV, PVVOLTAGEV, SOC_MODEV;
		char MQTT_HOSTIP[BMC_MAXHOST];
	};

#define HOST_SLOTS 17 //BMC host data slots
#define OPEN_HOST 9 // BMC host array index for those without a known IP address or MUI
#define BENERGY_INTEGRAL 720.0f // seconds per hour (3600) divided by BMC_DAQ CSV datastream update rate in seconds: currently 5 second update rate
#define MQTT_RETRY 10

#define HA_SW_DELAY     400000  // usecs
#define TOKEN_DELAY     600
#define GTI_TOKEN_DELAY 300

#define MAIN_DELAY      1250 // 1.0 msec comedi sample rate max
#define SYSTEMD_DELAY 20 // 5 seconds for OPi systemd bootup and networking to get going, 20 us for RPi

#define QOS             2

#define RDEV_SIZE 10

#define SLEEP_CODE      0
#define FLOAT_CODE      1

#define MBMQTT  4096 // mqtt received message buffer
#define CHECKMARK 1957
#define CHECKBYTE 0x57
	/*
	 * number of data items from daq_bmc board for serial data streams
	 */
#define CSV_COUNT 22

#define MAINS_HZ 60.0f
#define MAINS_HZ_LOW 45.0f
#define MAINS_HZ_HIGH 65.0f

#define CALIB_HV_LOW 50.0f
#define CALIB_HV_HIGH 83.0f

#define BSENSOR0_MAX_NEG  -125.0f
#define BSENSOR0_MAX_POS  125.0f
#define BSENSOR1_MAX_NEG  -40.0f
#define BSENSOR1_MAX_POS  40.0f


#define UPDATE_PACER  500 // MQTT and logging frequency to 0.01 seconds.
#define UPDATE_PACER_RPI2B 500
#define BAT_RUN_MAX 140.0f  // max displayed run time at current load
#define DRAIN_HOUR 1.0f
#define IDLE_DRAIN      1.0f // system battery losses in W

#define VALIDATE_LEN 55
#define BOOT_UPDATE 1 // number of CSV values to program values to update on system boot

#define BVSOC_SLOTS     12      // 24V LiFePO4 Battery to SOC data table slots

	static const uint32_t MQTT_ERRORS = 3;
	static const uint32_t MQTT_RETRYS = 10;

	/*
	 * maps the EM540 modbus registers to int32_t and uint16_t values
	 */
	typedef struct EM_data1 {
		volatile int32_t
		vl1n, vl2n, vl3n,
		vl1l2, vl2l3, vl3l1,
		al1, al2, al3,
		wl1, wl2, wl3,
		val1, val2, val3,
		varl1, varl2, varl3, // extra stuff
		vlnsys, vllsys, wsys, vasys, varsys;
		volatile int16_t
		pfl1, pfl2, pfl3, pfsys,
		phaseseq, hz;
	} EM_data1;

	typedef struct EM_data2 {
		volatile int64_t
		kwhpt, kvarhpt, kwhpp, kvarhpp,
		kwhpl1, kwhpl2, kwhpl3,
		kwhnt, kvarhnt, kwhnp, kvarhnp,
		kvaht, kvahp;
		volatile int32_t
		rhm, rhmk, rhmp, rhmkp,
		hz, rhlc;
	} EM_data2;

	enum mqtt_id {
		P8055_ID,
		FM80_ID,
		DUMPLOAD_ID,
		HA_ID,
		COMEDI_ID,
		LAST_MQTT_ID,
	};

	struct ha_flag_type {
		volatile MQTTClient_deliveryToken deliveredtoken, receivedtoken;
		volatile bool runner, rec_ok, reconnect;
		volatile int32_t ha_id, connection_error, connection_retry, reconnect_retrys;
		volatile int32_t var_update, energy_mode;
	};

	struct ha_daq_calib_type {
		uint16_t checkmark;
		bool newfile;
		bool oldfile, fileok, sane;
		uint64_t bmc_id[HOST_SLOTS];
		double offset4[HOST_SLOTS];
		double scalar4[HOST_SLOTS];
		double offset5[HOST_SLOTS];
		double scalar5[HOST_SLOTS];
		double A200_Z[HOST_SLOTS];
		double A200_S[HOST_SLOTS];
		double A100_Z[HOST_SLOTS];
		double A100_S[HOST_SLOTS];
	};

	struct ha_daq_hosts_type {
		char hosts[HOST_SLOTS][BMC_MAXHOST];
		char mqtt[HOST_SLOTS][BMC_MAXHOST];
		char clients[HOST_SLOTS][BMC_MAXHOST];
		char topics[HOST_SLOTS][BMC_MAXHOST];
		char listen[HOST_SLOTS][BMC_MAXHOST];
		char hname[HOST_SLOTS][BMC_MAXHOST];
		char bname[HOST_SLOTS][BMC_MAXHOST];
		double scalar[HOST_SLOTS], scalar4[HOST_SLOTS], scalar5[HOST_SLOTS];
		uint8_t hindex, bindex; // host array, calibration array
		uint32_t pacer[HOST_SLOTS];
		struct ha_daq_calib_type calib;
	};

	struct ha_csv_type {
		double acvolts, acamps, acwatts, acwatts_gti, acwatts_gti_abs, acva, acvar, acpf, achz, acwin, acwout, bvolts, pvolts, bamps, pamps, panel_watts, fm_online, fm_mode, em540_online, bsensor0, dcwin, dcwout, bmc_id;
		double l1watts, l2watts, l3watts, varsys;
		uint32_t d_id, boot_updates;
		double benergy, runtime, bsensor1, bsensor_tmp;
		uint32_t boot_wait;
		bool boot_volts, boot_once;
	};

	extern struct ha_flag_type ha_flag_vars_ss, ha_daq_hosts_type;
	extern struct ha_daq_hosts_type ha_daq_host;
	char * validate_bmc_text(const char *, bool *);
	extern struct bmc_settings S;
	extern struct ha_csv_type R;
	extern uint32_t addr16_h, addr16_l, addr32;

	void mqtt_bmc_data(MQTTClient, const char *);
	void delivered(void *, MQTTClient_deliveryToken);
	int32_t msgarrvd(void *, char *, int, MQTTClient_message *);
	void connlost(void *, char *);
	void showIP(void);
	void skeleton_daemon(void);
	void bmc_mqtt_init(const bool);
	char * log_time(bool);
	bool use_cal_file(FILE *, bool);

	void timer_callback(int32_t);
	void comedi_push_mqtt(void);
	bool get_bmc_serial(void);
	bool validate_ok(void);
	void set_bmc_timer(void);

#ifdef __cplusplus
}
#endif

#endif /* BMC_MQTT_H */


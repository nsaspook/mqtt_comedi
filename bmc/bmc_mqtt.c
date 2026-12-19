#include "bmc_mqtt.h"
#include <math.h>
#include <ifaddrs.h>
#include <sys/mman.h>
#include <sys/resource.h>

#define COEF            12.0f
#define channel_BADS 0xe

static const char *const FW_Date = __DATE__;
static const char *const FW_Time = __TIME__;
const int32_t MUI_RANGE_H = 0x250000;
const int32_t MUI_RANGE_L = 0x040000;

struct itimerval new_timer = {
	.it_value.tv_sec = CMD_SEC,
	.it_value.tv_usec = CMD_USEC,
	.it_interval.tv_sec = CMD_SEC,
	.it_interval.tv_usec = CMD_USEC,
};
struct itimerval old_timer;
time_t rawtime;
MQTTClient_connectOptions conn_opts_p = MQTTClient_connectOptions_initializer,
	conn_opts_sd = MQTTClient_connectOptions_initializer,
	conn_opts_ha = MQTTClient_connectOptions_initializer;
MQTTClient_message pubmsg = MQTTClient_message_initializer;
MQTTClient_deliveryToken token;
char hname[256], *hname_ptr = hname;
size_t hname_len = 12, mqtt_id = 5, mqtt_id_b = 6;
int32_t validate_failure;

/*
 * BMC default setting structure for local configuration setup from host config file
 */
struct bmc_settings S = {
	.BENERGYV = DBENERGY,
	.BVOLTAGEV = DBVOLTAGE,
	.PVENERGYV = DPVENERGY,
	.PVVOLTAGEV = DPVVOLTAGE,
	.SOC_MODEV = DSOC_MODE,
	.MQTT_HOSTIP = MQTT_HOST,
};

char tmp_test_ptr[SYSLOG_SIZ];

struct ha_flag_type ha_flag_vars_ss = {
	.runner = false,
	.receivedtoken = false,
	.deliveredtoken = false,
	.rec_ok = false,
	.ha_id = COMEDI_ID,
	.var_update = 0,
	.reconnect = false,
	.connection_error = 0,
};

// 24V LiFePO4 Battery to SOC data table slots, scale battery voltage to match
static const float bsoc_voltage[BVSOC_SLOTS] = {
	SOC_V_LOW,
	21.000f,
	21.500f,
	22.000f,
	23.500f,
	24.500f,
	25.500f,
	26.500f,
	27.700f,
	28.100f,
	28.300f,
	35.000f,
}; // SoC voltage guess

static const float bsoc_soc[BVSOC_SLOTS] = {
	0.01f,
	0.10f,
	0.20f,
	0.30f,
	0.50f,
	0.60f,
	0.65f,
	0.70f,
	0.90f,
	0.99f,
	1.00f,
	1.00f
}; // Battery SoC guess

struct ha_daq_hosts_type ha_daq_host = {
	.hosts[0] = "10.1.1.30", // HA server and full devices
	.hosts[1] = "10.1.1.39", // no HA server comedi_usb,vmk80xx
	.hosts[2] = "10.1.1.46", // no HA server
	.hosts[3] = "10.1.1.45", // HA server and full devices
	.hosts[4] = "10.1.1.40", // no HA server, OPi 1G testing system
	.hosts[5] = "10.1.1.166",
	.hosts[6] = "10.1.1.35", // no HA server AUXBMC
	.hosts[OPEN_HOST] = "10.1.1.255",
	.mqtt[0] = MQTT_HOST,
	.mqtt[1] = MQTT_HOST, // no HA server
	.mqtt[2] = MQTT_HOST, // no HA server
	.mqtt[3] = "10.1.1.45",
	.mqtt[4] = MQTT_HOST, // no HA server, has internal mqtt server
	.mqtt[5] = MQTT_HOST,
	.mqtt[6] = MQTT_HOST, // send data to here
	.mqtt[OPEN_HOST] = MQTT_HOST,
	.topics[0] = "comedi/bmc/data/bmc/1",
	.topics[1] = "comedi/bmc/data/bmc/2",
	.topics[2] = "comedi/bmc/data/bmc/3",
	.topics[3] = "comedi/bmc/data/bmc/4",
	.topics[4] = "comedi/bmc/data/bmc/5",
	.topics[5] = "comedi/bmc/data/bmc/6",
	.topics[6] = "comedi/bmc/data/bmc/7",
	.topics[OPEN_HOST] = "comedi/bmc/data/bmc/OH",
	.listen[0] = "comedi/bmc/listen/bmc/1",
	.listen[1] = "comedi/bmc/listen/bmc/2",
	.listen[2] = "comedi/bmc/listen/bmc/3",
	.listen[3] = "comedi/bmc/listen/bmc/4",
	.listen[4] = "comedi/bmc/listen/bmc/5",
	.listen[5] = "comedi/bmc/listen/bmc/6",
	.listen[6] = "comedi/bmc/listen/bmc/7",
	.listen[OPEN_HOST] = "comedi/bmc/listen/bmc/OH",
	.hname[0] = "RDAQ1",
	.hname[1] = "RDAQ2",
	.hname[2] = "RDAQ3",
	.hname[3] = "RDAQ4",
	.hname[4] = "RDAQ5",
	.hname[5] = "RDAQ6",
	.hname[6] = "RDAQ7",
	.hname[OPEN_HOST] = "RDAQ_OH",
	.bname[0] = "RDAQ1",
	.bname[1] = "RDAQ2",
	.bname[2] = "RDAQ3",
	.bname[3] = "RDAQ4",
	.bname[4] = "RDAQ5",
	.bname[5] = "RDAQ6",
	.bname[6] = "RDAQ7",
	.bname[OPEN_HOST] = "RDAQ_OH",
	.clients[0] = "Energy_Mqtt_BMC1",
	.clients[1] = "Energy_Mqtt_BMC2",
	.clients[2] = "Energy_Mqtt_BMC3",
	.clients[3] = "Energy_Mqtt_BMC4",
	.clients[4] = "Energy_Mqtt_BMC5",
	.clients[5] = "Energy_Mqtt_BMC6",
	.clients[6] = "Energy_Mqtt_BMC7",
	.clients[OPEN_HOST] = "Energy_Mqtt_BMC_OH",
	.scalar[0] = HV_SCALE0,
	.scalar[1] = HV_SCALE1,
	.scalar[2] = HV_SCALE2,
	.scalar[3] = HV_SCALE3,
	.scalar[4] = HV_SCALE4,
	.scalar[5] = HV_SCALE5,
	.scalar[6] = HV_SCALE6,
	.scalar[OPEN_HOST] = HV_SCALE_OPEN_HOST,
	.scalar4[0] = HV_SCALE4_0,
	.scalar4[1] = HV_SCALE4_1,
	.scalar4[2] = HV_SCALE4_2,
	.scalar4[3] = HV_SCALE4_3,
	.scalar4[4] = HV_SCALE4_4,
	.scalar4[5] = HV_SCALE4_5,
	.scalar4[6] = HV_SCALE4_6,
	.scalar4[OPEN_HOST] = HV_SCALE4_OPEN_HOST,
	.scalar5[0] = HV_SCALE5_0,
	.scalar5[1] = HV_SCALE5_1,
	.scalar5[2] = HV_SCALE5_2,
	.scalar5[3] = HV_SCALE5_3,
	.scalar5[4] = HV_SCALE5_4,
	.scalar5[5] = HV_SCALE5_5,
	.scalar5[6] = HV_SCALE5_6,
	.scalar5[OPEN_HOST] = HV_SCALE5_OPEN_HOST,
	.pacer[0] = UPDATE_PACER, // opiha
	.pacer[1] = UPDATE_PACER, // daq1
	.pacer[2] = UPDATE_PACER, // daq2
	.pacer[3] = UPDATE_PACER,
	.pacer[4] = UPDATE_PACER_RPI2B,
	.pacer[5] = UPDATE_PACER_RPI2B,
	.pacer[6] = UPDATE_PACER_RPI2B,
	.pacer[OPEN_HOST] = UPDATE_PACER_RPI2B,
	.hindex = 0,
	.bindex = 0,
	.calib.checkmark = CHECKMARK,
	.calib.bmc_id[0] = 0x0589B6, // bmc Q84 MUI online system board
	.calib.offset4[0] = HV_SCALE_OFFSET,
	.calib.scalar4[0] = HV_SCALE4_0,
	.calib.offset5[0] = HV_SCALE_OFFSET,
	.calib.scalar5[0] = HV_SCALE5_0,
	.calib.A200_Z[0] = A200_0_ZERO,
	.calib.A200_S[0] = A200_0_SCALAR,
	.calib.A100_Z[0] = A100_0_ZERO,
	.calib.A100_S[0] = A100_0_SCALAR,
	.calib.bmc_id[1] = 0, // K8055 (VM110) modified for two HV inputs
	.calib.offset4[1] = HV_SCALE_OFFSET,
	.calib.scalar4[1] = HV_SCALE4_1,
	.calib.offset5[1] = HV_SCALE_OFFSET,
	.calib.scalar5[1] = HV_SCALE5_1,
	.calib.A200_Z[1] = A200_0_ZERO,
	.calib.A200_S[1] = A200_0_SCALAR,
	.calib.A100_Z[1] = A100_0_ZERO,
	.calib.A100_S[1] = A100_0_SCALAR,
	.calib.bmc_id[2] = 0x05AE2B, // bmc Q84 MUI for shed monitor
	.calib.offset4[2] = HV_SCALE_OFFSET,
	.calib.scalar4[2] = HV_SCALE4_2,
	.calib.offset5[2] = HV_SCALE_OFFSET,
	.calib.scalar5[2] = HV_SCALE5_2,
	.calib.A200_Z[2] = A200_0_ZERO,
	.calib.A200_S[2] = A200_0_SCALAR,
	.calib.A100_Z[2] = A100_0_ZERO,
	.calib.A100_S[2] = A100_0_SCALAR,
	.calib.bmc_id[3] = 0x05ABB6, // bmc Q84 MUI enclosure board
	.calib.offset4[3] = HV_SCALE_OFFSET,
	.calib.scalar4[3] = HV_SCALE4_3,
	.calib.offset5[3] = HV_SCALE_OFFSET,
	.calib.scalar5[3] = HV_SCALE5_3,
	.calib.A200_Z[3] = A200_0_ZERO,
	.calib.A200_S[3] = A200_0_SCALAR,
	.calib.A100_Z[3] = A100_0_ZERO,
	.calib.A100_S[3] = A100_0_SCALAR,
	.calib.bmc_id[4] = 0x061DB5, // 57Q84 BMC testing board
	.calib.offset4[4] = HV_SCALE_OFFSET,
	.calib.scalar4[4] = HV_SCALE4_4,
	.calib.offset5[4] = HV_SCALE_OFFSET,
	.calib.scalar5[4] = HV_SCALE5_4,
	.calib.A200_Z[4] = A200_0_ZERO,
	.calib.A200_S[4] = A200_0_SCALAR,
	.calib.A100_Z[4] = A100_0_ZERO,
	.calib.A100_S[4] = A100_0_SCALAR,
	.calib.bmc_id[5] = 0x000700, // ni_daq_700 PCMCIA board
	.calib.offset4[5] = HV_SCALE_OFFSET,
	.calib.scalar4[5] = HV_SCALE4_0,
	.calib.offset5[5] = HV_SCALE_OFFSET,
	.calib.scalar5[5] = HV_SCALE5_0,
	.calib.A200_Z[5] = A200_0_ZERO,
	.calib.A200_S[5] = A200_0_SCALAR,
	.calib.A100_Z[5] = A100_0_ZERO,
	.calib.A100_S[5] = A100_0_SCALAR,
	.calib.bmc_id[6] = 0x05AA28, // auxbmc Q84 MUI enclosure board
	.calib.offset4[6] = HV_SCALE_OFFSET,
	.calib.scalar4[6] = HV_SCALE4_6,
	.calib.offset5[6] = HV_SCALE_OFFSET,
	.calib.scalar5[6] = HV_SCALE5_6,
	.calib.A200_Z[6] = A200_0_ZERO_6,
	.calib.A200_S[6] = A200_0_SCALAR_6,
	.calib.A100_Z[6] = A100_0_ZERO_6,
	.calib.A100_S[6] = A100_0_SCALAR_6,
	.calib.bmc_id[OPEN_HOST] = 0x000000, // BMC OPEN HOST
	.calib.offset4[OPEN_HOST] = HV_SCALE_OFFSET,
	.calib.scalar4[OPEN_HOST] = HV_SCALE4_0,
	.calib.offset5[OPEN_HOST] = HV_SCALE_OFFSET,
	.calib.scalar5[OPEN_HOST] = HV_SCALE5_0,
	.calib.A200_Z[OPEN_HOST] = A200_0_ZERO,
	.calib.A200_S[OPEN_HOST] = A200_0_SCALAR,
	.calib.A100_Z[OPEN_HOST] = A100_0_ZERO,
	.calib.A100_S[OPEN_HOST] = A100_0_SCALAR,
	.calib.sane = true,
};

static double ac0_filter(const double);
static double ac1_filter(const double);
static double bsensor0_filter(const double);
static double Volts_to_SOC(const double);
static int get_ip_16bit(char *);

struct ha_csv_type R = {
	.benergy = DBENERGY, // default running value, updates per run
	.runtime = BAT_RUN_MAX,
	.boot_wait = 0,
	.boot_volts = false,
	.boot_once = true,
	.boot_updates = 0,
}; // results from Q84 board

static uint32_t goods = 0, bads = 0, bads_resets = 0;
static bool ok_data = false, got_cal_data = false;

/** \file bmc_mqtt.c
 * show all assigned networking addresses and types
 * on the current machine
 * 
 * Match IP address to known BMC boards for HA MQTT access
 */
void showIP(void)
{
	struct ifaddrs *ifaddr, *ifa;
	int s;
	char host[BMC_MAXHOST];
	bool got_ipaddr = false;

	if (getifaddrs(&ifaddr) == -1) {
		perror("getifaddrs");
		exit(EXIT_FAILURE);
	}

	for (ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next) {
		if (ifa->ifa_addr == NULL)
			continue;

		s = getnameinfo(ifa->ifa_addr, sizeof(struct sockaddr_in), host, BMC_MAXHOST, NULL, 0, NI_NUMERICHOST);

		if (ifa->ifa_addr->sa_family == AF_INET) {
			if (s != 0) {
				exit(EXIT_FAILURE);
			}
			printf("\tInterface : <%s>\n", ifa->ifa_name);
			printf("\t  Address : <%s>\n", host);

			get_ip_16bit(host);

			/*
			 * match IP address to clients and topics
			 */
			ha_daq_host.hindex = OPEN_HOST; // default to open daq host
			ha_daq_host.bindex = ha_daq_host.hindex;
			strncpy((char *) &ha_daq_host.hosts[OPEN_HOST][0], host, BMC_MAXHOST);
			strncpy((char *) &ha_daq_host.mqtt[OPEN_HOST][0], S.MQTT_HOSTIP, BMC_MAXHOST);

			if (strcmp(host, &ha_daq_host.hosts[0][0]) == 0) {
				ha_daq_host.hindex = 0;
				got_ipaddr = true;
			}
			if (strcmp(host, &ha_daq_host.hosts[1][0]) == 0) {
				ha_daq_host.hindex = 1;
				got_ipaddr = true;
			}
			if (strcmp(host, &ha_daq_host.hosts[2][0]) == 0) {
				ha_daq_host.hindex = 2;
				got_ipaddr = true;
			}
			if (strcmp(host, &ha_daq_host.hosts[3][0]) == 0) {
				ha_daq_host.hindex = 3;
				got_ipaddr = true;
			}
			if (strcmp(host, &ha_daq_host.hosts[4][0]) == 0) {
				ha_daq_host.hindex = 4;
				got_ipaddr = true;
			}
			if (strcmp(host, &ha_daq_host.hosts[5][0]) == 0) {
				ha_daq_host.hindex = 5;
				got_ipaddr = true;
			}
			if (strcmp(host, &ha_daq_host.hosts[6][0]) == 0) {
				ha_daq_host.hindex = 6;
				got_ipaddr = true;
			}

			if (got_ipaddr) {
				ha_daq_host.bindex = ha_daq_host.hindex;
				goto showip_exit;
			}
		}
	}
showip_exit:
	freeifaddrs(ifaddr);
}

/*
 * setup ha_energy program to run as a background deamon
 * disconnect and exit foreground startup process
 */
void skeleton_daemon(void)
{
	pid_t pid;

	/* Fork off the parent process */
	pid = fork();

	/* An error occurred */
	if (pid < 0) {
		printf("\r\n%s DAEMON failure  LOG Version %s : MQTT Version %s\r\n", log_time(false), LOG_VERSION, MQTT_VERSION);
		exit(EXIT_FAILURE);
	}

	/* Success: Let the parent terminate */
	if (pid > 0) {
		exit(EXIT_SUCCESS);
	}

	/* On success: The child process becomes session leader */
	if (setsid() < 0) {
		exit(EXIT_FAILURE);
	}

	/* Catch, ignore and handle signals */
	/*TODO: Implement a working signal handler */
	//    signal(SIGCHLD, SIG_IGN);
	//    signal(SIGHUP, SIG_IGN);

	/* Fork off for the second time*/
	pid = fork();

	/* An error occurred */
	if (pid < 0) {
		exit(EXIT_FAILURE);
	}

	/* Success: Let the parent terminate */
	if (pid > 0) {
		exit(EXIT_SUCCESS);
	}

	/* Set new file permissions */
	umask(0);

	/* Change the working directory to the root directory */
	/* or another appropriated directory */
	chdir("/");

	/* Close all open file descriptors */
	int x;
	for (x = sysconf(_SC_OPEN_MAX); x >= 0; x--) {
		close(x);
	}
}

/*
 * sent the current UTC to the Dump Load controller
 */
char * log_time(bool log)
{
	static char time_log[RBUF_SIZ] = {0};
	time_t rawtime_log;
	int32_t len = 0;

	tzset();
	timezone = 0;
	daylight = 0;
	time(&rawtime_log);
	sprintf(time_log, "%s", ctime(&rawtime_log));
	len = strlen(time_log);
	time_log[len - 1] = 0; // munge out the return character
	if (log) {
		fprintf(fout, "%s ", time_log);
		fflush(fout);
	}
	return time_log;
}

/*
 * data update timer flag
 * and CMD_SEC seconds software time clock
 */
void timer_callback(int32_t signum)
{
	signal(signum, timer_callback);
	ha_flag_vars_ss.runner = true;
	E.thirty_sec_clock++;
	E.log_time_reset++;
}

/*
 * MQTT Broker connection errors can be fatal
 */
void connlost(void *context, char *cause)
{
	struct ha_flag_type *ha_flag = context;
	int32_t id_num = ha_flag->ha_id;
	static uint32_t times = 0;
	char * where = "Missing Topic";
	char * what = "Reconnection Error";

	// bug-out if no context variables passed to callback
	if (context == NULL) {
		id_num = -1;
		goto bugout; /// trouble in River-city
	}

	if (times++ > MQTT_RECONN) {
		goto bugout;
	} else {
		if (times > 1) {
			fprintf(fout, "%s Connection lost, retrying %d \n", log_time(false), times);
			fprintf(fout, "%s     cause: %s, h_id %d, c_id %d, %s \n", log_time(false), cause, id_num, 0, what);
			fprintf(fout, "%s MQTT DAEMON reconnect failure,  LOG Version %s : MQTT Version %s\n", log_time(false), LOG_VERSION, MQTT_VERSION);
		}
		fflush(fout);
		times = 0;
		return;
	}

bugout:
	fprintf(fout, "%s Connection lost, exit ha_energy program\n", log_time(false));
	fprintf(fout, "%s     cause: %s, h_id %d, c_id %d, %s \n", log_time(false), cause, id_num, 0, where);
	fprintf(fout, "%s MQTT DAEMON context is NULL failure,  LOG Version %s : MQTT Version %s\n", log_time(false), LOG_VERSION, MQTT_VERSION);
	fflush(fout);
	exit(EXIT_FAILURE);
}

/*
 * set the broker has message token
 */
void delivered(void *context, MQTTClient_deliveryToken dt)
{
	struct ha_flag_type *ha_flag = context;

	// bug-out if no context variables passed to callback
	if (context == NULL) {
		return;
	}
	ha_flag->deliveredtoken = dt;
}

bool use_cal_file(FILE * file, bool write)
{
	bool ret = false;

	return ret;
}

/** \file bmc_mqtt.c
 *
 *  boot startup init and MQTT broker reconnect
 */
void bmc_mqtt_init(const bool boot_init)
{
	if (boot_init) {
		usleep(SYSTEMD_DELAY); // for slow systemd systems with no rc.local support
		E.mqtt_count = 0;
		gethostname(hname, hname_len);
		hname[12] = 0;
		printf("\r\n  LOG Version %s : MQTT Version %s : Host Name %s\r\n", LOG_VERSION, MQTT_VERSION, hname);
		showIP();
		skeleton_daemon();
#ifdef LOG_TO_FILE
		fout = fopen(LOG_TO_FILE, "a");
		if (fout == NULL) {
			fout = fopen(LOG_TO_FILE_ALT, "a");
			if (fout == NULL) {
				fout = fopen(LOG_TO_FILE_ALT, "a+"); // create a new file
			}
		}
#else
		fout = stdout;
#endif

#ifdef CAL_FILE
		calfile = fopen(CAL_FILE, "r");
		if (calfile == NULL) {
			calfile = fopen(CAL_FILE_ALT, "r");
			if (calfile == NULL) {
				calfile = fopen(CAL_FILE, "a+"); // create a new file
				if (calfile != NULL) {
					ha_daq_host.calib.newfile = true;
				}
			} else {
				ha_daq_host.calib.oldfile = true;
			}
		} else {
			ha_daq_host.calib.oldfile = true;
		}
#endif
		fprintf(fout, "\r\n%s LOG Version %s : MQTT Version %s : Host Name %s", log_time(false), LOG_VERSION, MQTT_VERSION, hname);
		fflush(fout);

		set_bmc_timer();
	}

	if (ha_daq_host.hindex == OPEN_HOST) {
		strncpy((char *) &ha_daq_host.clients[OPEN_HOST][strlen(ha_daq_host.clients[OPEN_HOST])], (char *) &ha_daq_host.hosts[OPEN_HOST][0], BMC_MAXHOST);
	}

	if (strncmp(hname, TNAME, 6) == 0) {
		MQTTClient_create(&E.client_p, LADDRESS, (const char *) &ha_daq_host.topics[ha_daq_host.hindex],
			MQTTCLIENT_PERSISTENCE_NONE, NULL);
		conn_opts_p.keepAliveInterval = KAI;
		conn_opts_p.retryInterval = MQTT_RECONN;
		conn_opts_p.cleansession = true;
		hname_ptr = LADDRESS;
	} else {
		MQTTClient_create(&E.client_p, ha_daq_host.mqtt[ha_daq_host.hindex], (const char *) &ha_daq_host.clients[ha_daq_host.hindex],
			MQTTCLIENT_PERSISTENCE_NONE, NULL);
		conn_opts_p.keepAliveInterval = KAI;
		conn_opts_p.retryInterval = MQTT_RECONN;
		conn_opts_p.cleansession = true;
		hname_ptr = (char *) ha_daq_host.mqtt[ha_daq_host.hindex];
	}

	fprintf(fout, "\r\n%s Connect to MQTT server %s with client %s\n", log_time(false), hname_ptr, (const char *) &ha_daq_host.clients[ha_daq_host.hindex]);
	fflush(fout);
	MQTTClient_setCallbacks(E.client_p, &ha_flag_vars_ss, connlost, msgarrvd, delivered);
	if ((E.rc = MQTTClient_connect(E.client_p, &conn_opts_p)) != MQTTCLIENT_SUCCESS) {
		fprintf(fout, "%s Failed to connect MQTT server, return code %d %s, %s\n", log_time(false), E.rc, hname_ptr, (const char *) &ha_daq_host.clients[ha_daq_host.hindex]);
		fflush(fout);
		if (boot_init) {
			exit(EXIT_FAILURE);
		}
	}

	MQTTClient_subscribe(E.client_p, ha_daq_host.topics[ha_daq_host.hindex], QOS); // remote DAQ data for the HA_Energy system

	pubmsg.payload = "online";
	pubmsg.payloadlen = strlen("online");
	pubmsg.qos = QOS;
	pubmsg.retained = 0;
	ha_flag_vars_ss.deliveredtoken = 0;
	mlockall(MCL_CURRENT);
	setpriority(PRIO_PROCESS, 0, -1);
}

/*
 * set the timer for MQTT publishing sample speed
 * CMD_SEC sets the time in seconds
 */
void set_bmc_timer(void)
{
	setitimer(ITIMER_REAL, &new_timer, &old_timer);
	signal(SIGALRM, timer_callback);
}

int32_t msgarrvd(void *context, char *topicName, int topicLen, MQTTClient_message *message)
{
	int32_t i, ret = 1;
	const char* payloadptr;
	char buffer[MBMQTT];
	struct ha_flag_type *ha_flag = context;

	E.mqtt_count++;
	// bug-out if no context variables passed to callback
	if (context == NULL) {
		ret = -1;
		goto null_exit;
	}

#ifdef DEBUG_REC
	fprintf(fout, "Message arrived\n");
#endif
	/*
	 * move the received message into a processing holding buffer
	 */
	payloadptr = message->payload;
	if (message->payloadlen > MBMQTT - 1) {
		fprintf(fout, "%s Error: The received MQTT message is longer than the local message buffer %d\n", log_time(false), MBMQTT);
		ret = -1;
		ha_flag->rec_ok = false;
		E.comedi = false;
		goto null_exit;
	}
	for (i = 0; i < message->payloadlen; i++) {
		buffer[i] = *payloadptr++;
	}
	buffer[i] = 0; // make a null terminated C string

	// parse the JSON data in the holding buffer
	cJSON *json = cJSON_ParseWithLength(buffer, message->payloadlen);
	if (json == NULL) {
		const char *error_ptr = cJSON_GetErrorPtr();
		if (error_ptr != NULL) {
			fprintf(fout, "%s Error: %s NULL cJSON pointer\n", log_time(false), error_ptr);
		}
		ret = -1;
		ha_flag->rec_ok = false;
		E.comedi = false;
		goto error_exit;
	}

	/*
	 * MQTT messages for COMEDI
	 */
#ifdef DEBUG_REC
	fprintf(fout, "COMEDI MQTT data\r\n");
#endif
	cJSON *data_result = json;

	data_result = cJSON_GetObjectItemCaseSensitive(json, "Comedi_Request");

	if (cJSON_IsString(data_result) && (data_result->valuestring != NULL)) {
		fprintf(fout, "%s Comedi Trigger from MQTT server, Topic %s %s\n", log_time(false), topicName, data_result->valuestring);
		fflush(fout);
		ret = true;
	}
	E.comedi = true;

	// done with processing MQTT async message, set state flags
	ha_flag->receivedtoken = true;
	ha_flag->rec_ok = true;
	ha_flag_vars_ss.runner = true; // send data in response to received message of any type
	/*
	 * exit and delete/free resources. In steps depending of possible error conditions
	 */
error_exit:
	// delete the JSON object
	cJSON_Delete(json);
null_exit:
	// free the MQTT objects
	MQTTClient_freeMessage(&message);
	MQTTClient_free(topicName);
	fflush(fout);
	return ret;
}

/*
 * send Comedi variables to MQTT host
 */
void mqtt_bmc_data(MQTTClient client_p, const char * topic_p)
{
	cJSON *json;
	time_t rawtime;
	static uint32_t spam = 0;
	double Soc = 1.0f;
	int32_t client_status = MQTTCLIENT_SUCCESS;

	MQTTClient_message pubmsg = MQTTClient_message_initializer;
	MQTTClient_deliveryToken token;
	ha_flag_vars_ss.deliveredtoken = 0;

	//#define DIGITAL_ONLY

#ifndef DIGITAL_ONLY
	double over_sample = 0.0f; // over-sample avg;

	for (int i = 0; i < OVER_SAMP; i++) {
		if (bmc.BOARD == bmcboard) {
			over_sample += ac0_filter(get_adc_volts(channel_ANA4));
		} else {
			over_sample += ac0_filter(get_adc_volts(0));
		}
	}
	if (bmc.BOARD == bmcboard) {
		E.adc[channel_ANA4] = over_sample / (double) OVER_SAMP;
	} else {
		E.adc[channel_ANA0] = over_sample / (double) OVER_SAMP;
	}

	over_sample = 0.0f; // zero over-sample avg
	for (int i = 0; i < OVER_SAMP; i++) {
		if (bmc.BOARD == bmcboard) {
			over_sample += ac1_filter(get_adc_volts(channel_ANA5));
		} else {
			over_sample += ac1_filter(get_adc_volts(1));
		}
	}
	if (bmc.BOARD == bmcboard) {
		E.adc[channel_ANA5] = over_sample / (double) OVER_SAMP;
	} else {
		E.adc[channel_ANA1] = over_sample / (double) OVER_SAMP;
	}

	if (bmc.BOARD == bmcboard) {
		E.adc[channel_ANA0] = get_adc_volts(channel_ANA0);
		E.adc[channel_ANA1] = get_adc_volts(channel_ANA1);
		E.adc[channel_ANA2] = get_adc_volts(channel_ANA2);
		E.adc[channel_ANC6] = get_adc_volts(channel_ANC6);
		E.adc[channel_ANC7] = get_adc_volts(channel_ANC7);
		E.adc[channel_AND5] = get_adc_volts(channel_AND5);
		/*
		 * Battery 200A and 100A current sensors
		 */
		R.bsensor0 = lp_filter((E.adc[channel_ANA0] - ha_daq_host.calib.A200_Z[ha_daq_host.bindex]) * ha_daq_host.calib.A200_S[ha_daq_host.bindex], BSENSOR0, true);
		adc_specials(ADC_SPECIALS_bsensor1);
	}
#endif

	E.do_16b = bmc.dataout.dio_buf;
	E.di_16b = datain;

	if (get_bmc_serial()) {
		/*
		 * various data fix-ups and sanity checks
		 */
		R.acwin = R.acwatts_gti;
		R.acwatts_gti_abs = fabs(R.acwatts_gti); // absolute value for HA power/energy calculations
		if (R.acwatts > 0.0f) {
			R.acwout = R.acwatts; // utility power used
		} else {
			R.acwout = 0.0f;
		}

		if (R.bsensor0 < BSENSOR0_MAX_NEG || R.bsensor0 > BSENSOR0_MAX_POS) {
			R.bsensor0 = 0.001234f;
		}
		R.bsensor0 = calc_fixups(R.bsensor0, WIDE_ZERO); // reduce zero current noise

		if (R.bsensor0 * R.bvolts > 0.0f) {
			R.dcwin = calc_fixups(R.bsensor0 * R.bvolts, NO_NEG); // charge
			R.dcwout = 0.0f;
		} else {
			R.dcwout = fabs(R.bsensor0 * R.bvolts); // discharge
			R.dcwin = 0.0f;
		}

		if (R.bsensor1 < BSENSOR1_MAX_NEG || R.bsensor0 > BSENSOR1_MAX_POS) {
			R.bsensor1 = 0.001234f;
		}
		R.bsensor1 = calc_fixups(R.bsensor1, WIDE_ZERO); // reduce zero current noise


		if (R.achz < MAINS_HZ_LOW || R.achz > MAINS_HZ_HIGH) {
			R.achz = MAINS_HZ;
		}

		/*
		 * Create MQTT host and variable name prefixes
		 * Known BMC Q84 chip IDS use the defined HOST names while OPENHOST devices prefix the HEX chip id
		 */
		if (!got_cal_data && (R.bmc_id > 1.0f)) {
			char tmp_str[MAX_STRLEN];
			got_cal_data = true;
			if (ha_daq_host.bindex == OPEN_HOST) { // use HEX prefix
				snprintf(tmp_str, MAX_STRLEN, "%06"PRIX64"", (uint64_t) R.bmc_id); // host prefix
				strncpy(&ha_daq_host.hname[ha_daq_host.hindex][0], tmp_str, MAX_STRLEN);

				snprintf(tmp_str, MAX_STRLEN, "B%06"PRIX64"", (uint64_t) R.bmc_id); // variable prefix
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][0], tmp_str, MAX_STRLEN);

				mqtt_id = strlen(&ha_daq_host.hname[ha_daq_host.hindex][0]);
				mqtt_id_b = strlen(&ha_daq_host.bname[ha_daq_host.hindex][0]);
				fprintf(fout, "%s MQTT OPENHOST : %s : %06"PRIX64"\n", log_time(false), &ha_daq_host.hname[ha_daq_host.hindex][0], (uint64_t) R.bmc_id);
				snprintf(tmp_str, MAX_STRLEN, "Energy_Mqtt_BMC%06"PRIX64"", (uint64_t) R.bmc_id);
				strncpy(&ha_daq_host.clients[ha_daq_host.hindex][0], tmp_str, MAX_STRLEN);
				snprintf(tmp_str, MAX_STRLEN, "comedi/bmc/data/bmc/%06"PRIX64"", (uint64_t) R.bmc_id);
				strncpy(&ha_daq_host.topics[ha_daq_host.hindex][0], tmp_str, MAX_STRLEN);
				snprintf(tmp_str, MAX_STRLEN, "comedi/bmc/listen/bmc/%06"PRIX64"", (uint64_t) R.bmc_id);
				strncpy(&ha_daq_host.listen[ha_daq_host.hindex][0], tmp_str, MAX_STRLEN);
			} else { // use defined host data
				mqtt_id = 5;
				mqtt_id_b = mqtt_id;
			}
		}

		/*
		 * set to max battery energy if floating and battery is full
		 */
		if (got_cal_data && (R.fm_mode == 1) && (R.bvolts > DBFLOAT) && (fabs(R.bsensor0) < 0.5f) && (R.pvolts > 90.0f)) {
			R.benergy = S.BENERGYV;
		}

		// sanity checks for scalars
		if (ha_daq_host.calib.scalar4[ha_daq_host.bindex] > CALIB_HV_HIGH || ha_daq_host.calib.scalar4[ha_daq_host.bindex] < CALIB_HV_LOW) {
			ha_daq_host.calib.scalar4[ha_daq_host.bindex] = HV_SCALE4_0;
			ha_daq_host.calib.sane = false;
		}
		if (ha_daq_host.calib.scalar5[ha_daq_host.bindex] > CALIB_HV_HIGH || ha_daq_host.calib.scalar5[ha_daq_host.bindex] < CALIB_HV_LOW) {
			ha_daq_host.calib.scalar5[ha_daq_host.bindex] = ha_daq_host.calib.scalar4[ha_daq_host.bindex];
			ha_daq_host.calib.sane = false;
		}

		/*
		 * send operating logs to file
		 */
		if (ok_data) {
			fprintf(fout, "%s Sending Comedi data to MQTT server %s, Topic %s, DO 0x%.4x DI 0x%.6x, goods %d, bads %d:%d:%d, d_id %d\n", log_time(false), ha_daq_host.mqtt[ha_daq_host.hindex], topic_p, bmc.dataout.dio_buf, ~datain & 0x3fffff, goods, bads, bads_resets, ha_flag_vars_ss.reconnect_retrys, R.d_id);
		} else {
			if ((bmc.BOARD == bmcboard) && SERIAL_OPEN) {
				bads++;
				fprintf(fout, "%s Sending Comedi data to MQTT server %s, Topic %s, DO 0x%.4x DI 0x%.6x, DAQ %s, OK Data %d, bads %d:%d:%d, d_id %d, Overruns %d validate failure code %d\n", log_time(false), ha_daq_host.mqtt[ha_daq_host.hindex], topic_p, bmc.dataout.dio_buf, ~datain & 0x3fffff, tmp_test_ptr, ok_data, bads, bads_resets, ha_flag_vars_ss.reconnect_retrys, R.d_id, overrun, validate_failure);
				if (bads_resets > KAI) {
					bads = 0;
					bads_resets++;
					/*
					 * Try to restart hung SPI reads on SoC
					 * Try time delays next
					 */
					bump_serial();
					get_adc_volts(channel_BADS);
				}
			} else {
				fprintf(fout, "%s Sending Comedi data to MQTT server %s, Topic %s, DO 0x%.4x DI 0x%.6x\n", log_time(false), ha_daq_host.mqtt[ha_daq_host.hindex], topic_p, bmc.dataout.dio_buf, datain);
			}
		}
		memset(daq_bmc_data_text, 0, MAX_STRLEN);
		if (bmc.BOARD == bmcboard) {
			/*
			 * alternate current sensor values depending on ID
			 */
			if (R.d_id == DC2_CMD) {
				R.bsensor_tmp = R.bsensor1;
			} else {
				R.bsensor_tmp = R.bsensor0;
			}
			if (ha_daq_host.calib.sane) {
				fprintf(fout, "ANA0 %6.3fV, ANA1 %6.3fV, ANA2 %6.3fV, ANA4 %6.3fV, ANA5 %6.3fV, AND5 %6.3fV, Battery Sensor %6.3fA, : Host Index %d, Scalar Index %d, Scalar ANA4 %7.4f, Scalar ANA5 %7.4f Serial 0X%X\n",
					get_adc_volts(channel_ANA0), get_adc_volts(channel_ANA1), get_adc_volts(channel_ANA2),
					E.adc[channel_ANA4], E.adc[channel_ANA5], E.adc[channel_AND5], R.bsensor_tmp, ha_daq_host.hindex, ha_daq_host.bindex, ha_daq_host.calib.scalar4[ha_daq_host.bindex], ha_daq_host.calib.scalar5[ha_daq_host.bindex],
					(uint8_t) daq_bmc_data[0]);
			} else {
				fprintf(fout, "ANA0 %6.3fV, ANA1 %6.3fV, ANA2 %6.3fV, ANA4 %6.3fV, ANA5 %6.3fV, AND5 %6.3fV, Battery Sensor %6.3fA, : Host Index %d, Scalar Index %d, \033[1mScalar ANA4 %7.4f\033[0m, \033[1mScalar ANA5 %7.4f\033[0m Serial 0X%X\n",
					get_adc_volts(channel_ANA0), get_adc_volts(channel_ANA1), get_adc_volts(channel_ANA2),
					E.adc[channel_ANA4], E.adc[channel_ANA5], E.adc[channel_AND5], R.bsensor_tmp, ha_daq_host.hindex, ha_daq_host.bindex, ha_daq_host.calib.scalar4[ha_daq_host.bindex], ha_daq_host.calib.scalar5[ha_daq_host.bindex],
					(uint8_t) daq_bmc_data[0]);
			}
		} else {
			fprintf(fout, "ANA0 %6.3fV, ANA1 %6.3fV : Scalar Index %d, Scalar ANA4 %6.4f, Scalar ANA5 %6.4f\n",
				get_adc_volts(channel_ANA0), get_adc_volts(channel_ANA1),
				ha_daq_host.hindex, ha_daq_host.scalar4[ha_daq_host.hindex], ha_daq_host.scalar5[ha_daq_host.hindex]);
		}
		fflush(fout);
		E.mqtt_count++;
		E.sequence++;

		/*
		 * Battery energy calculations and fixes
		 */
		if (R.boot_volts && (R.boot_wait++ > 2)) { // find boot battery energy from voltage table
			R.boot_volts = false;
			Soc = Volts_to_SOC(R.bvolts * S.SOC_MODEV); // convert to 24vdc standard Soc table
			if (R.bvolts > DBVOLTAGE_TOO_LOW) {
				R.benergy = S.BENERGYV*Soc;
			} else {
				R.benergy = S.BENERGYV * 0.01f; // dead or disconnected battery
			}
		} else {
			R.benergy = R.benergy + ((bsensor0_filter(R.bsensor0) * R.bvolts) / BENERGY_INTEGRAL); // 5 seconds per sample interval
		}

		if (R.benergy > S.BENERGYV) {
			R.benergy = S.BENERGYV;
		}
		if (R.benergy < 0.0f) {
			R.benergy = 0.0f;
		}

		/*
		 * Battery run-time calculations at current battery load
		 */
		if ((bsensor0_filter(R.bsensor0) + 0.001f) * (R.bvolts + 0.001f) > 0.00001f) {
			R.runtime = (R.benergy / DRAIN_HOUR) / IDLE_DRAIN;
			if (R.runtime > BAT_RUN_MAX) {
				R.runtime = BAT_RUN_MAX;
			}
			if (R.runtime < 0.0001f) {
				R.runtime = 0.0001f;
			}
		} else {
			R.runtime = (R.benergy / DRAIN_HOUR) / ((fabs(bsensor0_filter(R.bsensor0) * R.bvolts) + IDLE_DRAIN));
			if (R.runtime > BAT_RUN_MAX) {
				R.runtime = BAT_RUN_MAX;
			}
			if (R.runtime < 0.0001f) {
				R.runtime = 0.0001f;
			}
		}

		json = cJSON_CreateObject();
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "name", BMC_MAXHOST);
		cJSON_AddStringToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (const char *) &ha_daq_host.clients[ha_daq_host.hindex]);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "board", BMC_MAXHOST);
		cJSON_AddStringToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (const char *) bmc.BNAME);

		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "ipaddr", BMC_MAXHOST);
		cJSON_AddStringToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (const char *) &ha_daq_host.hosts[ha_daq_host.hindex]);

		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "sequence", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], E.sequence);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "d_id", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.d_id); // data stream ID
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "mqtt_do_16b", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) E.do_16b);
		if (bmc.BOARD == bmcboard) {
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "mqtt_di_24b", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) datain);
		} else {
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "mqtt_di_16b", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) E.di_16b);
		}
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_adc0", BMC_MAXHOST);
		if (bmc.BOARD == bmcboard) {
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], E.adc[channel_ANA4]);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_adc1", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], E.adc[channel_ANA5]);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bsamps0", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.bsensor0);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bsamps1", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.bsensor1);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bswatts0", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.bsensor0 * R.bvolts);
		} else {
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], E.adc[channel_ANA0]);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_adc1", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], E.adc[channel_ANA1]);
		}
		/*
		 * parse the string for variable values
		 * set MQTT data per the data-stream ID
		 */
		if (bmc.BOARD == bmcboard) { // EM540 and FM80 data
			switch (R.d_id) {
			case DC2_CMD:
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_vl1n", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acvolts);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_vl2n", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acamps);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_vl3n", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwatts);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_al2", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwatts_gti);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_wl3", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acva);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_wsys", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acvar);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_pfl1", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acpf);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_pfl2", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.achz);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bank_energy", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], S.BENERGYV);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bank_voltage", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], S.BVOLTAGEV);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_pv_energy", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], S.PVENERGYV);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_pv_voltage", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], S.PVVOLTAGEV);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bank_daq_energy", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.panel_watts);

				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_wl1n", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.l1watts);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_wl2n", BMC_MAXHOST);
				if (ha_daq_host.hindex == 1) { // PZEM L2 connected to 240VAC
					cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.l2watts * 1.0f); // power
				} else {
					cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.l2watts);
				}
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_wl3n", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.l3watts);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_varsys", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.varsys);
				break;
			case DC1_CMD:
			default:
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acvolts", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acvolts);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acamps", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acamps);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acwatts", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwatts);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acwatts_gti", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwatts_gti);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acwatts_gti_abs", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwatts_gti_abs);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acva", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acva);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acvar", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acvar);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acpf", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acpf);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_achz", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.achz);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acwin", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwin);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_acwout", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.acwout);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_dcwin", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.dcwin);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_dcwout", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.dcwout);
				strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_panel_watts", BMC_MAXHOST);
				cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.panel_watts);
				break;
			}

			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bvolts", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.bvolts);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_pvolts", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.pvolts);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bamps", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.bamps);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_pamps", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.pamps);

			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_fm_online", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.fm_online);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_fm_mode", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.fm_mode);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_em540_online", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.em540_online);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_bmc_id", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.bmc_id);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_benergy", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.benergy);
			strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "bmc_runtime", BMC_MAXHOST);
			cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], R.runtime);
		}
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "build_date", BMC_MAXHOST);
		cJSON_AddStringToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], FW_Date);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "build_time", BMC_MAXHOST);
		cJSON_AddStringToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], FW_Time);

		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "link_goods", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) goods);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "link_bads", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) bads);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "link_bads_resets", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) bads_resets);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "link_retrys", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) ha_flag_vars_ss.reconnect_retrys);

		time(&rawtime);
		strncpy(&ha_daq_host.bname[ha_daq_host.hindex][mqtt_id_b], "sequence_time", BMC_MAXHOST);
		cJSON_AddNumberToObject(json, (const char *) &ha_daq_host.bname[ha_daq_host.hindex], (double) rawtime);
		// convert the cJSON object to a JSON string
		char *json_str = cJSON_Print(json);

		pubmsg.payload = json_str;
		pubmsg.payloadlen = strlen(json_str);
		pubmsg.qos = QOS;
		pubmsg.retained = 0;

		if ((client_status = MQTTClient_publishMessage(client_p, topic_p, &pubmsg, &token)) != MQTTCLIENT_SUCCESS) {
			ha_flag_vars_ss.connection_error++;
			fprintf(fout, "%s MQTTClient_publishMessage error: %d\r\n", log_time(false), client_status);
			fflush(fout);
		};
		// a busy, wait loop for the async delivery thread to complete
		{
			uint32_t waiting = 0;
			while (ha_flag_vars_ss.deliveredtoken != token) {
				usleep(TOKEN_DELAY);
				if (waiting++ > MQTT_RETRY) {
					if (spam++ > 1) {
						fprintf(fout, "%s SW mqtt_bmc_data, Still Waiting, timeout\r\n", log_time(false));
						fflush(fout);
						spam = 0;
					}
					break;
				} else {
					spam = 0;
				}
			};
		}

		cJSON_free(json_str);
		cJSON_Delete(json);
		BMC4.bmc_flag = true;
	}
}

/*
 * main program function to send Comedi data to the MQTT server
 */
void comedi_push_mqtt(void)
{
	mqtt_bmc_data(E.client_p, ha_daq_host.topics[ha_daq_host.hindex]);
}

static double ac0_filter(const double raw)
{
	static double accum = 0.0f;
	static double coef = COEF;
	accum = accum - accum / coef + raw;
	return accum / coef;
}

static double ac1_filter(const double raw)
{
	static double accum = 0.0f;
	static double coef = COEF;
	accum = accum - accum / coef + raw;
	return accum / coef;
}

static double bsensor0_filter(const double raw)
{
	static double accum = 0.0f;
	static double coef = COEF;
	accum = accum - accum / coef + raw;
	return accum / coef;
}

/*
 * check the BMC CSV data string for proper format, size and check-mark
 */
char * validate_bmc_text(const char * text, bool * valid)
{
	char tmp_test_ptr[SYSLOG_SIZ], *tmp_p = (char *) text;
	uint32_t len = 0, starts = 0, checkmark = 0;
	bool end_data = false;
	char *jtoken;

	validate_failure = 0;
	strncpy(tmp_test_ptr, text, SYSLOG_SIZ - 1);
	valid[0] = true;
	if (tmp_test_ptr[0] == '^') {
		starts++;
		tmp_p = (char *) &text[0]; // return pointer to start of possible data
		if ((len = strlen(tmp_test_ptr)) >= VALIDATE_LEN) {
			for (int i = 1; i <= len; i++) {
				if (tmp_test_ptr[i] == '^') {
					starts++;
					end_data = false;
					tmp_p = (char *) &text[i]; // return pointer to start of possible data
				}
				if (tmp_test_ptr[i] == '~') {
					if (starts) {
						end_data = true;
					}
				}
			}
			if (end_data == false) {
				valid[0] = false;
				validate_failure = 3;
			}
			strncpy(tmp_test_ptr, tmp_p, SYSLOG_SIZ - 1);
			jtoken = strtok(tmp_test_ptr, ",");
			if (jtoken != NULL) {
				for (int i = 0; i < CSV_COUNT; i++) {
					jtoken = strtok(NULL, ",");
					if (jtoken == NULL) {
						valid[0] = false;
						validate_failure = 4;
					}
				}
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL) {
					checkmark = atoi(jtoken);
					if (checkmark != CHECKMARK) {
						valid[0] = false;
						validate_failure = 6;
					}
				} else {
					valid[0] = false;
					validate_failure = 5;
				}
			}
		} else {
			valid[0] = false;
			validate_failure = 2; // data frame length error
		}
	} else {
		valid[0] = false;
		validate_failure = 1; // no/incorrect ASCII data-frame character
	}

	return tmp_p;
}

bool validate_ok(void)
{
	return ok_data;
}

/*
 * static SOC table for 24vdc LiFePO4, scale bvoltage to the correct voltage range
 */
double Volts_to_SOC(const double bvoltage)
{
	uint32_t slot;
	double soc = 0.80f;

	/*
	 * walk up the table
	 */
	for (slot = 0; slot < BVSOC_SLOTS; slot++) {
		if (bvoltage >= bsoc_voltage[slot]) {
			soc = bsoc_soc[slot];
		}
	}
	return soc;
}

/*
 * parse data from the Comedi MEMORY serial stream
 */
bool get_bmc_serial(void)
{
	static uint32_t pacer = 1001;
	bool ret = false;

	if (pacer++ > ha_daq_host.pacer[ha_daq_host.hindex]) {
		char *tmp_ptr, *jtoken;

		pacer = 0;
		ret = true;
		strncpy(tmp_test_ptr, daq_bmc_data_buf, SYSLOG_SIZ);
		tmp_ptr = validate_bmc_text(daq_bmc_data_buf, &ok_data);
		strncpy(daq_bmc_data_buf, tmp_ptr, SYSLOG_SIZ - 1);
		if (ok_data) {
			goods++;
			jtoken = strtok(daq_bmc_data_buf, ",");
			if (jtoken != NULL) {
				/*
				 * parse the string for variable values
				 */
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.d_id = atoi(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acvolts = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acamps = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acwatts = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acwatts_gti = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acva = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acvar = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.acpf = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.achz = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL) {
					R.bvolts = atof(jtoken);
					if (R.boot_once) {
						R.boot_volts = true;
						R.boot_updates++;
					}
				}
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.pvolts = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.bamps = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.pamps = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.panel_watts = atof(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.fm_online = atoi(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.fm_mode = atoi(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL)
					R.em540_online = atoi(jtoken);
				jtoken = strtok(NULL, ",");
				if (jtoken != NULL) { // get the Q84 MUI
					R.bmc_id = atoll(jtoken);
				}
				if (R.d_id == DC1_CMD) {
					jtoken = strtok(NULL, ","); // set the calibration data from the Q84
					if (jtoken != NULL)
						ha_daq_host.calib.scalar4[ha_daq_host.bindex] = atof(jtoken);
					jtoken = strtok(NULL, ",");
					if (jtoken != NULL)
						ha_daq_host.calib.scalar5[ha_daq_host.bindex] = atof(jtoken);
					jtoken = strtok(NULL, ",");
					if (jtoken != NULL)
						ha_daq_host.calib.A200_Z[ha_daq_host.bindex] = atof(jtoken);
					jtoken = strtok(NULL, ",");
					if (jtoken != NULL) {
						ha_daq_host.calib.A200_S[ha_daq_host.bindex] = atof(jtoken);
					}
				} else {
					if (R.d_id == DC2_CMD) {
						jtoken = strtok(NULL, ","); // set the calibration data from the Q84
						if (jtoken != NULL)
							R.l1watts = atof(jtoken);
						jtoken = strtok(NULL, ",");
						if (jtoken != NULL)
							R.l2watts = atof(jtoken);
						jtoken = strtok(NULL, ",");
						if (jtoken != NULL)
							R.l3watts = atof(jtoken);
						jtoken = strtok(NULL, ",");
						if (jtoken != NULL) {
							R.varsys = atof(jtoken);
						}
					}
				}

				/*
				 * check for several possible CSV data updates to variables
				 */
				if (R.boot_updates >= BOOT_UPDATE) {
					R.boot_once = false;
				}
			}
		} else {
			if (bmc.BOARD != bmcboard) {
				ha_daq_host.bindex = 1; // default to K8055 (VM110) device on USB
			}
		}
	}
	return ret;
}

static unsigned long ip_to_long(int a, int b, int c, int d)
{
	return((unsigned long) a << 24) |
		((unsigned long) b << 16) |
		((unsigned long) c << 8) |
		(unsigned long) d;
}

static int octet_valid(int v)
{
	return(v >= 0 && v <= 255);
}

static int get_ip_16bit(char *host)
{
	int a, b, c, d;

	if (sscanf(host, "%d.%d.%d.%d", &a, &b, &c, &d) != 4) {
		printf("Error: invalid format. Use A.B.C.D\n");
		return 1;
	}

	if (!octet_valid(a) || !octet_valid(b) || !octet_valid(c) || !octet_valid(d)) {
		printf("Error: each octet must be 0-255.\n");
		return 1;
	}

	addr16_h = ((unsigned long) a << 8) |
		(unsigned long) b;
	addr16_l = ((unsigned long) c << 8) |
		(unsigned long) d;
	addr32 = ip_to_long(a, b, c, d);

	return 0;
}
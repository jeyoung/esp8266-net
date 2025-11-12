#include "mem.h"
#include "osapi.h"
#include "user_interface.h"
#include "uart.h"
#include "espconn.h"

#include "main.h"

#ifndef WIFI_SSID
#define WIFI_SSID "MY_SSID"
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "MY_PASSWORD"
#endif

#define BUTTON_PIN 0
#define LED_PIN 2

#define SPI_FLASH_SIZE_MAP 2

enum
{
	IDLE,
	WIFI_DISCONNECTED,
	WIFI_CONNECTING,
	WIFI_CONNECTED,
	TCP_DISCONNECTED,
	TCP_CONNECTING,
	TCP_CONNECTED,
	TCP_BROKEN
} state;

static os_timer_t os_timer;

/* Connect to wifi
 */
static void wifi_connect()
{
	const char *this_ssid = WIFI_SSID;
	const char *this_password = WIFI_PASSWORD;

	state = WIFI_CONNECTING;

	// Set wifi to station mode
	wifi_set_opmode_current(0x01);

	// Configure wifi
	struct station_config config = {0};
	os_memcpy(&config.ssid, this_ssid, os_strlen(this_ssid));
	os_memcpy(&config.password, this_password, os_strlen(this_password));
	wifi_station_set_config_current(&config);

	// Start connection
	wifi_station_connect();
}

static void tcp_connected(void *arg)
{
	state = TCP_CONNECTED;

	char *request = "GET / HTTP/1.1\r\nHost: raspi\r\n\r\n";

	struct espconn *espconn = (struct espconn *)arg;
	espconn_send(espconn, (uint8 *)request, os_strlen(request));
}

static void tcp_disconnected(void *arg)
{
	state = TCP_DISCONNECTED;
}

static void tcp_broken(void *arg, sint8 err)
{
	state = TCP_BROKEN;
}

static void tcp_sent_data(void *arg)
{
}

static void tcp_received_data(void *arg, char *data, unsigned short len)
{
	struct espconn *espconn = (struct espconn *)arg;
	os_printf("Received: %s\r\n", data);
}

static void tcp_host_found(const char *name, ip_addr_t *addr, void *arg)
{
	state = TCP_CONNECTING;

	struct espconn *espconn = (struct espconn *)arg;
	espconn->type = ESPCONN_TCP;
	espconn->state = ESPCONN_NONE;
	espconn->proto.tcp = (esp_tcp *)os_zalloc(sizeof(esp_tcp));
	espconn->proto.tcp->remote_port = 80;
	for (size_t i=0; i<4; i++)
		espconn->proto.tcp->remote_ip[i] = *((uint8 *)&addr->addr+i);
	espconn_regist_connectcb(espconn, tcp_connected);
	espconn_regist_disconcb(espconn, tcp_disconnected);
	espconn_regist_reconcb(espconn, tcp_broken);
	espconn_regist_sentcb(espconn, tcp_sent_data);
	espconn_regist_recvcb(espconn, tcp_received_data);
	espconn_connect(espconn);
}

static void tcp_connect()
{
	state = TCP_CONNECTING;

	const char *hostname = "raspi";

	struct espconn *espconn = (struct espconn *)os_zalloc(sizeof(struct espconn));
	ip_addr_t addr = {0};
	espconn_gethostbyname(espconn, hostname, &addr, tcp_host_found);
}

static void wifi_expect_connected()
{
	if (wifi_station_get_connect_status() == STATION_GOT_IP)
		state = WIFI_CONNECTED;
}

/* Main timer tick handler
 */
static void main_on_timer(void *arg)
{
	switch (state) {
		case IDLE:
			GPIO_OUTPUT_SET(LED_PIN, 1);
			os_printf("Idle\r\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_DISCONNECTED;
			break;

		case WIFI_DISCONNECTED:
			wifi_connect();
			break;

		case WIFI_CONNECTING:
			os_printf("Wifi connecting...\r\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_CONNECTING;
			break;

		case WIFI_CONNECTED:
			os_printf("Wifi connected\r\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_DISCONNECTED;
			else
				tcp_connect();
			break;

		case TCP_DISCONNECTED:
			os_printf("TCP disconnected\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_DISCONNECTED;
			else
				tcp_connect();
			break;

		case TCP_CONNECTING:
			os_printf("TCP connecting...\r\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_DISCONNECTED;
			else
				state = TCP_CONNECTING;
			break;

		case TCP_CONNECTED:
			os_printf("TCP connected\r\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_DISCONNECTED;
			else
				state = TCP_CONNECTED;
			break;

		case TCP_BROKEN:
			os_printf("TCP broken\n");
			wifi_expect_connected();
			if (state != WIFI_CONNECTED)
				state = WIFI_DISCONNECTED;
			else
				tcp_connect();
			break;
	}
}

/* User-defined intialisation
 */
void ICACHE_FLASH_ATTR user_init(void)
{
	uart_init(BIT_RATE_115200, BIT_RATE_115200);
	gpio_init();

	os_timer_disarm(&os_timer);
	os_timer_setfn(&os_timer, &main_on_timer, (void *)NULL);
	os_timer_arm(&os_timer, 250, 1);
}

void ICACHE_FLASH_ATTR user_pre_init(void)
{
	bool rc;
	static const partition_item_t part_table[] =
	{
		{SYSTEM_PARTITION_RF_CAL, 0xfb000, 0x1000},
		{SYSTEM_PARTITION_PHY_DATA, 0xfc000, 0x1000},
		{SYSTEM_PARTITION_SYSTEM_PARAMETER, 0xfd000, 0x3000},
	};

	rc = system_partition_table_regist(part_table,
			sizeof(part_table)/sizeof(part_table[0]),
			SPI_FLASH_SIZE_MAP);

	if (rc)
		goto done;

	os_printf("Error while registering partitions\r\n");
	while (1) ;

done:
}

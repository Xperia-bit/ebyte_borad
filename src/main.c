#include <zephyr/types.h>
#include <stddef.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/hci.h>

#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/device.h>
#include <zephyr/kernel.h>

#include <nrf_sys_event.h>

#include "print.h"
#include "imu.h"
#include "sensor.h"

#define DEVICE_NAME CONFIG_BT_DEVICE_NAME
#define DEVICE_NAME_LEN (sizeof(DEVICE_NAME) - 1)

// 设置延时间隔
#define SLEEP_TIME_MS	1000

// 使能引脚
#define SENSOR_NODE DT_ALIAS(sensorsw)
static const struct gpio_dt_spec sensor_enable = GPIO_DT_SPEC_GET(SENSOR_NODE, gpios);

// pwr-key
#define PWR_NODE	DT_ALIAS(pwrkey) 
static const struct gpio_dt_spec pwr_key = GPIO_DT_SPEC_GET(PWR_NODE, gpios);
static struct gpio_callback pwr_key_cb_data;		//按键事件回调
static uint32_t last_button_press_ms;				//消抖
#define BUTTON_DEBOUNCE_MS	20

// 广播数据
static const struct bt_data ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_NO_BREDR),	//不支持经典蓝牙	所有 Nordic 设备必须设置
	BT_DATA_BYTES(BT_DATA_UUID16_ALL, 0xaa, 0xfe),
	BT_DATA_BYTES(BT_DATA_SVC_DATA16,
		      0xaa, 0xfe, /* Eddystone UUID */
		      0x10, /* Eddystone-URL frame type */
		      0x00, /* Calibrated Tx power at 0m */
		      0x00, /* URL Scheme Prefix http://www. */
		      'z', 'e', 'p', 'h', 'y', 'r',
		      'p', 'r', 'o', 'j', 'e', 'c', 't',
		      0x08) /* .org */
};

// 广播扫描回应数据
static const struct bt_data sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, DEVICE_NAME, DEVICE_NAME_LEN),
};

int system_init(void);
static void bt_ready(int err);
void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins);

int main(void)
{
	df_print_init();
	k_msleep(5000);

	int err;
	uint8_t count = 0;

	struct imu_sample imu;
	struct sensor_sample_bundle sensors;
	int ret;
	int imu_ret;
	int64_t next_sensor_log = 0;
	int64_t next_imu_log = 0;

	df_print("Starting Beacon Demo\n");

	//系统初始化
	system_init();

	/* 初始化蓝牙 */
	err = bt_enable(bt_ready);
	if (err) {
		df_print("Bluetooth init failed (err %d)\n", err);
	}

	while(1)
	{
		count ++;
		df_print("count=%d",count);
		k_msleep(SLEEP_TIME_MS);

		imu_ret = imu_fetch(&imu);
		if (k_uptime_get() >= next_sensor_log) {
			ret = sensor_fetch_all(&sensors);
			if (ret == 0) {
				if (sensors.pressure_valid || sensors.temperature_valid) {
					df_print("baro: pressure=%.3f kPa temp=%.3f C altitude=%.3f m\n",
						sensors.pressure_kpa,
						sensors.temperature_c,
						sensors.altitude_m);
				}
			}

			next_sensor_log = k_uptime_get() + 500;
		}

		if (imu_ret == 0 && k_uptime_get() >= next_imu_log) {
			df_print("imu: acc=(%.3f %.3f %.3f) gyro=(%.3f %.3f %.3f)\n",
					imu.accel_mps2[0], imu.accel_mps2[1], imu.accel_mps2[2],
					imu.gyro_rps[0], imu.gyro_rps[1], imu.gyro_rps[2]);
			next_imu_log = k_uptime_get() + 100;
		}
	}
	return 0;
}

int system_init(void)
{
	int ret;
	// 初始化使能引脚
	gpio_is_ready_dt(&sensor_enable);
	gpio_pin_configure_dt(&sensor_enable, GPIO_OUTPUT_INACTIVE);
	// 初始化pwr-key
	device_is_ready(pwr_key.port);
	gpio_pin_configure_dt(&pwr_key, GPIO_INPUT | GPIO_PULL_UP);
	gpio_pin_interrupt_configure_dt(&pwr_key, GPIO_INT_EDGE_TO_ACTIVE);		//设置button的中断模式->按下激活时触发
	gpio_init_callback(&pwr_key_cb_data, button_pressed, BIT(pwr_key.pin)); 	
	gpio_add_callback(pwr_key.port, &pwr_key_cb_data);
	df_print("system init ok\n");
	// 使能传感器电源
	gpio_pin_set_dt(&sensor_enable, 1);
	k_msleep(1000);
	// 初始化加速度计
	// ret = device_init(bmp_dev);
    // if (ret && ret != -EALREADY) {
    //     df_print("device_init bmp581 failed: %d\n", ret);
	// }
	// 初始化 BMP580，使用 Bosch BMP5 SensorAPI
    ret = sensor_init_all();
    if (ret != 0) {
        df_print("sensor_init_all failed: %d\n", ret);
        return ret;
    }
	// 初始化IMU
	ret = device_init(imu_dev);
	if (ret && ret != -EALREADY) {
		df_print("device_init imu failed: %d\n", ret);
	}
	// 检查初始化
	// ret = sensor_init_all();
	// if (ret != 0) {
	// 	df_print("sensor_init_all failed: %d\n", ret);
	// 	return 0;
	// }
	// 检查初始化
	ret = imu_init();
	if (ret != 0) {
		df_print("imu_init failed: %d\n", ret);
		return 0;
	}
	return 1;
}

static void bt_ready(int err)
{
	if (err) {
		df_print("Bluetooth init failed (err %d)\n", err);
		return;
	}

	df_print("Bluetooth initialized\n");

	/* 开启广播 */
	// 使用设备的固定身份地址广播，而不是每次启动都随机生成新地址，不可连接
	err = bt_le_adv_start(BT_LE_ADV_NCONN_IDENTITY, ad, ARRAY_SIZE(ad),
			      sd, ARRAY_SIZE(sd));
	if (err) {
		df_print("Advertising failed to start (err %d)\n", err);
		return;
	}
}

// 把中断执行的任务放在另一个队列中执行，不占用中断
void button_work(struct k_work *work)
{
	df_print("button press!\n");
};
K_WORK_DEFINE(button_wk,button_work);
// 按键中断回调函数
void button_pressed(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	uint32_t now = k_uptime_get_32();

	ARG_UNUSED(dev);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);

	if ((now - last_button_press_ms) < BUTTON_DEBOUNCE_MS) {
		return;
	}

	last_button_press_ms = now;
	k_work_submit(&button_wk);
}

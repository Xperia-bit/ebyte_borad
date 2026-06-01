/* main.c - Application main entry point */

/*
 * Copyright (c) 2015-2016 Intel Corporation
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/types.h>
#include <stddef.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/hci.h>

// #include <zephyr/drivers/uart.h>
#include "print.h"

#define DEVICE_NAME CONFIG_BT_DEVICE_NAME
#define DEVICE_NAME_LEN (sizeof(DEVICE_NAME) - 1)

// 设置延时间隔
#define SLEEP_TIME_MS	1000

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

int main(void)
{
	df_print_init();
	k_msleep(5000);

	int err;
	uint8_t count = 0;

	df_print("Starting Beacon Demo\n");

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
	}
	return 0;
}

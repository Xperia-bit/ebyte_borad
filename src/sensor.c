// sensor.c - Bosch BMP5 SensorAPI for BMP580 / BMP581

#include "sensor.h"
#include "print.h"

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>

#include "bmp5.h"

#define SEA_LEVEL_PRESSURE_KPA 101.325

/*
 * 直接使用 i2c22 总线。
 * 你的 BMP580 地址目前是 0x46。
 */
#define BMP5_I2C_NODE DT_NODELABEL(i2c22)
#define BMP5_I2C_ADDR 0x46

static const struct device *const bmp5_i2c_dev = DEVICE_DT_GET(BMP5_I2C_NODE);

static struct bmp5_dev bmp5;
static struct bmp5_osr_odr_press_config bmp5_osr_odr_cfg;
static uint16_t bmp5_i2c_addr = BMP5_I2C_ADDR;

static double pressure_to_altitude_m(double pressure_kpa)
{
    return 44330.0 * (1.0 - pow(pressure_kpa / SEA_LEVEL_PRESSURE_KPA, 0.1903));
}

/*
 * Bosch BMP5 SensorAPI I2C read callback
 */
static int8_t bmp5_i2c_read(uint8_t reg_addr, uint8_t *reg_data, uint32_t len, void *intf_ptr)
{
    uint16_t dev_addr = *(uint16_t *)intf_ptr;

    int ret = i2c_write_read(
        bmp5_i2c_dev,
        dev_addr,
        &reg_addr,
        1,
        reg_data,
        len
    );

    if (ret != 0) {
        df_print("bmp5 i2c_read reg=0x%02X len=%u failed: %d\n",
                 reg_addr, len, ret);
        return BMP5_E_COM_FAIL;
    }

    return BMP5_OK;
}

/*
 * Bosch BMP5 SensorAPI I2C write callback
 */
static int8_t bmp5_i2c_write(uint8_t reg_addr, const uint8_t *reg_data, uint32_t len, void *intf_ptr)
{
    uint16_t dev_addr = *(uint16_t *)intf_ptr;

    /*
     * Bosch API 一般一次写 1~几字节。
     * 这里给 64 字节缓冲，足够常规寄存器写入。
     */
    uint8_t buf[64];

    if (len + 1 > sizeof(buf)) {
        df_print("bmp5 i2c_write too long: %u\n", len);
        return BMP5_E_COM_FAIL;
    }

    buf[0] = reg_addr;
    memcpy(&buf[1], reg_data, len);

    int ret = i2c_write(
        bmp5_i2c_dev,
        buf,
        len + 1,
        dev_addr
    );

    if (ret != 0) {
        df_print("bmp5 i2c_write reg=0x%02X len=%u failed: %d\n",
                 reg_addr, len, ret);
        return BMP5_E_COM_FAIL;
    }

    return BMP5_OK;
}

/*
 * Bosch BMP5 SensorAPI delay callback
 */
static void bmp5_delay_us(uint32_t period, void *intf_ptr)
{
    ARG_UNUSED(intf_ptr);
    k_usleep(period);
}

int sensor_init_all(void)
{
    int8_t rslt;

    if (!device_is_ready(bmp5_i2c_dev)) {
        df_print("bmp5 i2c bus not ready\n");
        return -ENODEV;
    }

    memset(&bmp5, 0, sizeof(bmp5));
    memset(&bmp5_osr_odr_cfg, 0, sizeof(bmp5_osr_odr_cfg));

    bmp5.intf = BMP5_I2C_INTF;
    bmp5.read = bmp5_i2c_read;
    bmp5.write = bmp5_i2c_write;
    bmp5.delay_us = bmp5_delay_us;
    bmp5.intf_ptr = &bmp5_i2c_addr;

    rslt = bmp5_init(&bmp5);
    if (rslt != BMP5_OK) {
        df_print("bmp5_init failed: %d\n", rslt);
        return -EIO;
    }

    df_print("bmp5 init ok, chip_id=0x%02X\n", bmp5.chip_id);

    rslt = bmp5_get_osr_odr_press_config(&bmp5_osr_odr_cfg, &bmp5);
    if (rslt != BMP5_OK) {
        df_print("bmp5_get_osr_odr_press_config failed: %d\n", rslt);
        return -EIO;
    }

    bmp5_osr_odr_cfg.press_en = BMP5_ENABLE;
    bmp5_osr_odr_cfg.osr_t = BMP5_OVERSAMPLING_8X;
    bmp5_osr_odr_cfg.osr_p = BMP5_OVERSAMPLING_8X;
    bmp5_osr_odr_cfg.odr = BMP5_ODR_10_HZ;

    rslt = bmp5_set_osr_odr_press_config(&bmp5_osr_odr_cfg, &bmp5);
    if (rslt != BMP5_OK) {
        df_print("bmp5_set_osr_odr_press_config failed: %d\n", rslt);
        return -EIO;
    }

    rslt = bmp5_set_power_mode(BMP5_POWERMODE_NORMAL, &bmp5);
    if (rslt != BMP5_OK) {
        df_print("bmp5_set_power_mode failed: %d\n", rslt);
        return -EIO;
    }

    k_msleep(100);

    df_print("bmp5 sensor init done\n");
    return 0;
}

int sensor_fetch_all(struct sensor_sample_bundle *sample)
{
    int8_t rslt;
    struct bmp5_sensor_data data = {0};

    if (sample == NULL) {
        return -EINVAL;
    }

    *sample = (struct sensor_sample_bundle){0};

    /*
     * 你当前下载的 Bosch BMP5 API 是三个参数版本：
     * bmp5_get_sensor_data(sensor_data, osr_odr_press_cfg, dev)
     */
    rslt = bmp5_get_sensor_data(&data, &bmp5_osr_odr_cfg, &bmp5);
    if (rslt != BMP5_OK) {
        df_print("bmp5_get_sensor_data failed: %d\n", rslt);
        return -EIO;
    }

    /*
     * Bosch API 中 pressure 通常是 Pa，temperature 是 摄氏度。
     * 所以这里 Pa -> kPa。
     */
    sample->pressure_kpa = (double)data.pressure / 1000.0;
    sample->temperature_c = (double)data.temperature;
    sample->altitude_m = pressure_to_altitude_m(sample->pressure_kpa);
    sample->pressure_valid = true;
    sample->temperature_valid = true;

    df_print("bmp5: pressure=%.3f kPa temp=%.3f C altitude=%.3f m\n",
             sample->pressure_kpa,
             sample->temperature_c,
             sample->altitude_m);

    return 0;
}
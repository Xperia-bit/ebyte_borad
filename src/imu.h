#ifndef IMU_H_
#define IMU_H_

#include <stdint.h>

struct imu_sample {
	double timestamp_s;
	float accel_mps2[3];
	float gyro_rps[3];
};

extern const struct device *const imu_dev;

int imu_init(void);
int imu_fetch(struct imu_sample *sample);

#endif

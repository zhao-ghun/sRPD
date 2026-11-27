#ifndef __MPU6050_H__
#define __MPU6050_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"
#include <stdint.h>

uint8_t MPU6050_Init(void); // 初始化MPU6050

void MPU6050_ReadAngle(float *pitch, float *roll, float *yaw); // 读姿态角

uint8_t MPU_Run(void); // 进行MPU6050模式

#ifdef __cplusplus
}
#endif

#endif /* __MPU6050_H__ */
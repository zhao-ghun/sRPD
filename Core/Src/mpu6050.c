#include "mpu6050.h"
#include "key.h"
#include "display.h"
#include "i2c.h"

#include <math.h>

#define MPU_ADDR         0xD0 // 地址

/* -----------------------------------------------------------------------------
 * 寄存器地址(来自DeepSeek)
 * -------------------------------------------------------------------------- */
#define REG_SMPLRT_DIV   0x19   /*采样率分频 */
#define REG_CONFIG       0x1A   /* 低通滤波 */
#define REG_GYRO_CONFIG  0x1B   /* 陀螺量程 */
#define REG_ACCEL_CONFIG 0x1C   /* 加速度量程 */
#define REG_ACCEL_XOUT_H 0x3B   /* 连续 14 字节数据 */
#define REG_GYRO_ZOUT_H  0x47   /* GZ 高字节（低字节 0x48）*/
#define REG_PWR_MGMT_1   0x6B   /* 电源管理 */
#define REG_WHO_AM_I     0x75   /* 芯片 ID */

static uint8_t  s_ready = 0;
static float    s_pitch = 0.0f;
static float    s_roll  = 0.0f;
static float    s_yaw   = 0.0f;
static float    s_gz_bias = 0.0f;
static uint32_t s_last_tick = 0;

static void wr(uint8_t reg, uint8_t val)
{
    HAL_I2C_Mem_Write(&hi2c1, MPU_ADDR, reg, I2C_MEMADD_SIZE_8BIT, &val, 1, 50);
}

static uint8_t rd(uint8_t reg)
{
    uint8_t val = 0;

    HAL_I2C_Mem_Read(&hi2c1, MPU_ADDR, reg, I2C_MEMADD_SIZE_8BIT, &val, 1, 50);
    return val;
}

/* -----------------------------------------------------------------------------
 * 初始化(来自DeepSeek)
 * -------------------------------------------------------------------------- */
uint8_t MPU6050_Init(void)
{
    uint8_t i, id;
    int32_t sum = 0;

    HAL_Delay(50);                       /* 上电后等它内部稳定 */

    /* 没接芯片时读回 0x00，总线被拉高时读回 0xFF；
     * 0x68(MPU6050) / 0x70(MPU6500) / 0x71(MPU9250) 都算正常 */
    id = rd(REG_WHO_AM_I);
    if ((id == 0x00) || (id == 0xFF))
    {
        char err[] = "MPU6050 ERROR";

        Display_Error(err);

        HAL_I2C_DeInit(&hi2c1);          /* 防止把 I2C 总线卡死 */
        MX_I2C1_Init();

        s_ready = 0;
        return 0;
    }

    wr(REG_PWR_MGMT_1, 0x00);            /* 退出睡眠模式 */
    HAL_Delay(10);
    wr(REG_PWR_MGMT_1, 0x01);            /* 时钟源 = X 轴陀螺 PLL */
    wr(REG_SMPLRT_DIV, 0x07);            /* 采样率 1kHz/(1+7) = 125Hz */
    wr(REG_CONFIG, 0x03);                /* 低通滤波 44Hz */
    wr(REG_GYRO_CONFIG, 0x00);           /* 陀螺 ±250°/s，131 LSB/(°/s) */
    wr(REG_ACCEL_CONFIG, 0x00);          /* 加速度 ±2g */

    HAL_Delay(20);

    /* ---- 陀螺 Z 轴零偏校准：静止时读 100 次求平均 ----
     * 偏航角靠积分，这点零偏会被一直累加，所以必须先减掉。
     * 注意：上电这 0.2 秒板子要保持静止。*/
    for (i = 0; i < 100; i++)
    {
        uint8_t b[2];

        HAL_I2C_Mem_Read(&hi2c1, MPU_ADDR, REG_GYRO_ZOUT_H, I2C_MEMADD_SIZE_8BIT, b, 2, 50);
        sum += (int16_t)((b[0] << 8) | b[1]);
        HAL_Delay(2);
    }
    s_gz_bias = (float)sum / 100.0f;

    s_pitch = 0.0f;
    s_roll  = 0.0f;
    s_yaw   = 0.0f;
    s_last_tick = HAL_GetTick();
    s_ready = 1;
    return 1;
}

// 读数据并解算
void MPU6050_ReadAngle(float *pitch, float *roll, float *yaw)
{
    uint8_t buf[14];
    int16_t ax, ay, az, gx, gy, gz;
    float   dt, acc_pitch, acc_roll, gyro_pitch, gyro_roll, gyro_yaw;

    // 读数据
    HAL_I2C_Mem_Read(&hi2c1, MPU_ADDR, REG_ACCEL_XOUT_H, I2C_MEMADD_SIZE_8BIT, buf, 14, 50);

    ax = (int16_t)((buf[0]  << 8) | buf[1]);
    ay = (int16_t)((buf[2]  << 8) | buf[3]);
    az = (int16_t)((buf[4]  << 8) | buf[5]);
  
    gx = (int16_t)((buf[8]  << 8) | buf[9]);
    gy = (int16_t)((buf[10] << 8) | buf[11]);
    gz = (int16_t)((buf[12] << 8) | buf[13]);

    // 采样间隔
    dt = (float)(HAL_GetTick() - s_last_tick) / 1000.0f;
    s_last_tick = HAL_GetTick();
    if ((dt <= 0.0f) || (dt > 0.5f)) dt = 0.02f;

    // 俯仰/横滚角
    acc_pitch = atan2f((float)(-ax), sqrtf((float)ay * ay + (float)az * az)) * 57.29578f;
    acc_roll  = atan2f((float)ay, (float)az) * 57.29578f;

    gyro_pitch = (float)gx / 131.0f;
    gyro_roll  = (float)gy / 131.0f;

    s_pitch = 0.98f * (s_pitch + gyro_pitch * dt) + 0.02f * acc_pitch;
    s_roll  = 0.98f * (s_roll  + gyro_roll  * dt) + 0.02f * acc_roll;

    //偏航角
    gyro_yaw = ((float)gz - s_gz_bias) / 131.0f;
    s_yaw += gyro_yaw * dt;

    //限制角度
    while (s_yaw >  180.0f) s_yaw -= 360.0f;
    while (s_yaw < -180.0f) s_yaw += 360.0f;

    *pitch = s_pitch;
    *roll  = s_roll;
    *yaw   = s_yaw;
}

uint8_t MPU_Run(void)
{
    float pitch, roll, yaw;

    if (!s_ready)
    {
        char err[] = "MPU6050 ERROR";

        Display_Error(err);
        if (Key_Take()) return 1;
        HAL_Delay(100);
        return 0;
    }

    MPU6050_ReadAngle(&pitch, &roll, &yaw);
    Display_MPU(pitch, roll, yaw);

    if (Key_Take()) return 1;

    HAL_Delay(30);
    return 0;
}
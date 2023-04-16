#ifndef BMI320_H_
#define BMI320_H_

#include <linux/kfifo.h>
#include <linux/spi/spi.h>
#include <linux/spinlock.h>
#include <linux/iio/iio.h>
#include <linux/iio/buffer.h>
#include <linux/iio/sysfs.h>
#include <linux/iio/kfifo_buf.h>
#include <linux/iio/trigger.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/trigger_consumer.h>

#define BMI3_CHIP_ID_ADDR                        0x00
#define BMI3_STATUS_ADDR                         0x02
#define BMI3_ACC_X_ADDR                          0x03
#define BMI3_GYR_X_ADDR                          0x06
#define BMI3_TEMP_ADDR                           0x09
#define BMI3_TIME0_ADDR                          0x0A//LSW
#define BMI3_TIME1_ADDR                          0x0B//MSW

#define BMI3_INT_STATUS_1_ADDR                   0x0D//clear-on-read
#define BMI3_INT_STATUS_2_ADDR                   0x0E

#define BMI3_FEATURE_IO0_ADDR                    0x10
#define BMI3_FEATURE_IO1_ADDR                    0x11
#define BMI3_FEATURE_IO2_ADDR                    0x12
#define BMI3_FEATURE_IO3_ADDR                    0x13
#define BMI3_FEATURE_IO_STATUS_ADDR              0x14

#define BMI3_FIFO_LENGTH_ADDR                    0x15//fill state in WORDS
#define BMI3_FIFO_DATA_ADDR                      0x16
//#define BMI3_FEAT_PAGE_ADDR                      0x2F
//#define BMI3_FEATURES_REG_ADDR                   0x30
#define BMI3_ACC_CONF_ADDR                       0x20
#define BMI3_GYR_CONF_ADDR                       0x21

#define BMI3_ALT_ACC_CONF_ADDR                   0x28
#define BMI3_ALT_GYR_CONF_ADDR                   0x29
#define BMI3_ALT_CONF_ADDR                       0x2A

//#define BMI3_FIFO_DOWNS_ADDR                     0x45
#define BMI3_FIFO_WTM_ADDR                       0x35
#define BMI3_FIFO_CONF_ADDR                      0x36
#define BMI3_FIFO_CTRL_ADDR                      0x37
#define BMI3_INT_IO_CTRL_ADDR                    0x38//config the electrical behavior of irq pins
#define BMI3_INT_MAP1_FEAT_ADDR                  0x3A
#define BMI3_INT_MAP2_FEAT_ADDR                  0x3B
#define BMI3_FEATURE_CTRL_ADDR                   0x40
#define BMI3_FEATURE_TX_ADDR                     0x41
#define BMI3_FEATURE_DATA_ADDR                   0x42
#define BMI3_FEATURE_DATA_STATUS_ADDR            0x43
#define BMI3_FEATURE_ENGINE_STATUS_ADDR          0x42

//#define BMI3_INT_MAP_DATA_ADDR                   0x58
#define BMI3_IF_SPI_CONF_ADDR                    0x50//spi3 or spi4 mode
#define BMI3_IF_DRV_CONF_ADDR                    0x51//io pad strength config
#define BMI3_IF_I2C_CONF_ADDR                    0x52//i2c config
#define BMI3_ACC_SELF_TEST_ADDR                  0x6D
#define BMI3_GYR_SELF_TEST_AXES_ADDR             0x6E
#define BMI3_GYR_USR_GAIN_0_ADDR                 0x78
#define BMI3_CMD_REG_ADDR                        0x7E

/*! @name BMI3 DMA address */
/* self-test */
#define BMI3_DMA_ST_RESULT_ADDR                  0x24
#define BMI3_DMA_ST_SELECT_ADDR                  0x25
/* self-calibration */
#define BMI3_GYR_SC_SELECT_ADDR                  0x26
#define BMI3_GYR_SC_ST_CFG_ADDR                  0x27

/*! @name BMI3 I2C address */
#define BMI3_I2C_PRIM_ADDR                       0x68
#define BMI3_I2C_SEC_ADDR                        0x69

/*! @name BMI3 Commands */
#define BMI3_SELF_TEST_CMD_LSW                   0x00
#define BMI3_SELF_TEST_CMD_MSW                   0x01
#define BMI3_SELF_CALI_CMD_LSW                   0x01// sc for gyro
#define BMI3_SELF_CALI_CMD_MSW                   0x01
#define BMI3_ABT_SC_CMD_LSW                      0x00// abort a running self-cali
#define BMI3_ABT_SC_CMD_MSW                      0x02
#define BMI3_USR_GAIN_CMD_LSW                    0x01
#define BMI3_USR_GAIN_CMD_MSW                    0x03
#define BMI3_SOFT_RESET_CMD_LSW                  0xAF
#define BMI3_SOFT_RESET_CMD_MSW                  0xDE

/*! @name mask definition for status register , all flags are clear-on-read*/
#define BMI3_POR_RDY_MASK                        0x00//1 after power up or sw-reset
#define BMI3_DRDY_TEMP_MASK                      0x20
#define BMI3_DRDY_GYR_MASK                       0x40
#define BMI3_DRDY_ACC_MASK                       0x80

/*! @name Bit position for status register*/
#define BMI3_POR_RDY_POS                         0x00
#define BMI3_DRDY_TEMP_POS                       0x05
#define BMI3_DRDY_GYR_POS                        0x06
#define BMI3_DRDY_ACC_POS                        0x07

/*! @name Mask definitions for SPI read/write address */
#define BMI3_SPI_RD_MASK                         0x80
#define BMI3_SPI_WR_MASK                         0x7F

/*! @name Mask definition for config version */
#define BMI3_CONFIG_MAJOR_MASK                   0x3C0
#define BMI3_CONFIG_MINOR_MASK                   0x3F

/*! @name Macro to define X Y and Z axis for an array */
#define BMI3_X_AXIS                              0
#define BMI3_Y_AXIS                              1
#define BMI3_Z_AXIS                              2

/******************************************************************************/
/*! @name        Sensor Macro Definitions                 */
/******************************************************************************/
/*!  @name Macros to define BMI3 sensor/feature types */
#define BMI3_ACCEL                         0
#define BMI3_GYRO                          1
#define BMI3_SIG_MOTION                    3
#define BMI3_ANY_MOTION                    4
#define BMI3_NO_MOTION                     5
#define BMI3_STEP_DETECTOR                 6
#define BMI3_STEP_COUNTER                  7
#define BMI3_STEP_ACTIVITY                 8
#define BMI3_GYRO_GAIN_UPDATE              9
#define BMI3_TILT                          10
#define BMI3_UP_HOLD_TO_WAKE               11
#define BMI3_GLANCE_DETECTOR               12
#define BMI3_WAKE_UP                       13
#define BMI3_ORIENTATION                   14
#define BMI3_FLAT                          17
#define BMI3_EXT_SENS_SYNC                 18
#define BMI3_WRIST_GESTURE                 19
#define BMI3_WRIST_WEAR_WAKE_UP            20
#define BMI3_WRIST_WEAR_WAKE_UP_WH         21
#define BMI3_WRIST_GESTURE_WH              22
#define BMI3_LP_FILTER                     23
#define BMI3_STEP_COUNTER_PARAMS           24

#define BMI3_TEMP                          25
#define BMI3_ACCEL_SELF_TEST               26
#define BMI3_GYRO_SELF_OFF                 27
#define BMI3_ACTIVITY_RECOGNITION          28
#define BMI3_MAX_BURST_LEN                 29
#define BMI3_AXIS_MAP                      30
#define BMI3_SENS_MAX_NUM                  31
#define BMI3_GYRO_CROSS_SENSE              34
#define BMI3_ACTIVITY_RECOGNITION_SETTINGS 38

#define BMI320_REG_CHIP_ID	0x00
#define BMI320_REG_DEV_STATUS	0x01
#define BMI320_REG_SNS_STATUS	0x02
#define BMI320_ACC_CONF_ADDR    0x20
#define BMI320_GYR_CONF_ADDR    0x21
#define BMI3_ACC_X_ADDR         0x03
#define BMI320_CHIP_ID_VAL_0	0x40
#define BMI320_CHIP_ID_VAL_1	0x41

#define BMI320_REG_PMU_STATUS	0x03

/* X axis data low byte address, the rest can be obtained using axis offset */
#define BMI320_REG_DATA_MAGN_XOUT_L	0x04
#define BMI320_REG_DATA_GYRO_XOUT_L	0x0C
#define BMI320_REG_DATA_ACCEL_XOUT_L	0x12

#define BMI320_REG_ACCEL_CONFIG		0x40
#define BMI320_ACCEL_CONFIG_ODR_MASK	GENMASK(3, 0)
#define BMI320_ACCEL_CONFIG_BWP_MASK	GENMASK(6, 4)

#define BMI320_REG_ACCEL_RANGE		0x41
#define BMI320_ACCEL_RANGE_2G		0x03
#define BMI320_ACCEL_RANGE_4G		0x05
#define BMI320_ACCEL_RANGE_8G		0x08
#define BMI320_ACCEL_RANGE_16G		0x0C

#define BMI320_REG_GYRO_CONFIG		0x42
#define BMI320_GYRO_CONFIG_ODR_MASK	GENMASK(3, 0)
#define BMI320_GYRO_CONFIG_BWP_MASK	GENMASK(5, 4)

#define BMI320_REG_GYRO_RANGE		0x43
#define BMI320_GYRO_RANGE_2000DPS	0x00
#define BMI320_GYRO_RANGE_1000DPS	0x01
#define BMI320_GYRO_RANGE_500DPS	0x02
#define BMI320_GYRO_RANGE_250DPS	0x03
#define BMI320_GYRO_RANGE_125DPS	0x04

#define BMI320_REG_CMD			0x7E
#define BMI320_CMD_ACCEL_PM_SUSPEND	0x10
#define BMI320_CMD_ACCEL_PM_NORMAL	0x11
#define BMI320_CMD_ACCEL_PM_LOW_POWER	0x12
#define BMI320_CMD_GYRO_PM_SUSPEND	0x14
#define BMI320_CMD_GYRO_PM_NORMAL	0x15
#define BMI320_CMD_GYRO_PM_FAST_STARTUP	0x17
#define BMI320_CMD_SOFTRESET		0xAF

#define BMI320_REG_DUMMY		0x7F

#define BMI320_ACCEL_PMU_MIN_USLEEP	3800
#define BMI320_GYRO_PMU_MIN_USLEEP	80000
#define BMI320_SOFTRESET_USLEEP		1000

#define BMI320_CHANNEL(_type, _axis, _index) {			\
	.type = _type,						\
	.modified = 1,						\
	.channel2 = IIO_MOD_##_axis,				\
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),		\
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE) |  \
		BIT(IIO_CHAN_INFO_SAMP_FREQ),			\
	.scan_index = _index,					\
	.scan_type = {						\
		.sign = 's',					\
		.realbits = 16,					\
		.storagebits = 16,				\
		.endianness = IIO_LE,				\
	},							\
}

enum _mpu_err {
	MPU_SUCCESS = 0,
	MPU_FAIL = 1,
	MPU_READ_FAIL = 2,
	MPU_WRITE_FAIL = 3,
};

/* scan indexes follow DATA register order */
enum bmi320_scan_axis {
	BMI320_SCAN_EXT_MAGN_X = 0,
	BMI320_SCAN_EXT_MAGN_Y,
	BMI320_SCAN_EXT_MAGN_Z,
	BMI320_SCAN_RHALL,
	BMI320_SCAN_GYRO_X,
	BMI320_SCAN_GYRO_Y,
	BMI320_SCAN_GYRO_Z,
	BMI320_SCAN_ACCEL_X,
	BMI320_SCAN_ACCEL_Y,
	BMI320_SCAN_ACCEL_Z,
	BMI320_SCAN_TIMESTAMP,
};

enum bmi320_sensor_type {
	BMI320_ACCEL	= 0,
	BMI320_GYRO,
	BMI320_EXT_MAGN,
	BMI320_NUM_SENSORS /* must be last */
};

struct struct_bmi320_data {
	s64 timestamps;
	int *raw_data;
};

struct bmi320_data {
#define TIMESTAMP_FIFO_SIZE 32
	struct iio_trigger  *trig;
	spinlock_t time_stamp_lock;
	struct spi_device *spi;
	u8 fifo_packet_size;
	int fifo_cnt_threshold;
	int *buf;
	struct struct_bmi320_data *data_push;
	int gpio;
	struct regmap *regmap;
	DECLARE_KFIFO(timestamps, long long, TIMESTAMP_FIFO_SIZE);
};

struct bmi320_regs {
	u8 data; /* LSB byte register for X-axis */
	u8 config;
	u8 config_odr_mask;
	u8 config_bwp_mask;
	u8 range;
	u8 pmu_cmd_normal;
	u8 pmu_cmd_suspend;
};

struct bmi320_scale {
	u8 bits;
	int uscale;
};

struct bmi320_odr {
	u8 bits;
	int odr;
	int uodr;
};

extern const struct regmap_config bmi320_regmap_config;

int bmi320_core_probe(struct spi_device *spi, struct regmap *regmap,
		      const char *name, bool use_spi);
void bmi320_core_remove(struct device *dev);
irqreturn_t bmi320_irq_handler(int irq, void *p);
irqreturn_t bmi320_read_fifo_fn(int irq, void *p);
void bmi320_remove_trigger(struct bmi320_data *st);
int bmi320_probe_trigger(struct iio_dev *indio_dev);
int bmi320_write(unsigned int reg, unsigned int val);
int bmi320_read(unsigned int reg, unsigned int *val);
int bmi320_read_fifo(u8 *buf, u16 *out_buf, const int reg,const int size);

#endif  /* BMI320_H_ */

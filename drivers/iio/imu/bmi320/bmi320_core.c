/*
 * BMI320 - Bosch IMU (accel, gyro plus external magnetometer)
 *
 * Copyright (c) 2016, Intel Corporation.
 *
 * This file is subject to the terms and conditions of version 2 of
 * the GNU General Public License.  See the file COPYING in the main
 * directory of this archive for more details.
 *
 * IIO core driver for BMI320, with support for I2C/SPI busses
 *
 * TODO: magnetometer, interrupts, hardware FIFO
 */
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/acpi.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/spinlock.h>
#include <linux/spi/spi.h>
#include <linux/iio/iio.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/buffer.h>
#include <linux/iio/sysfs.h>
#include <linux/workqueue.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/uaccess.h>

#include "bmi320.h"

#define DEV_NAME "bmi320_driver"
#define	BMI320_DEV_NAME	"bmi320_iio"

const struct regmap_config bmi320_regmap_config = {
	.reg_bits = 8,
	.val_bits = 16,
};
EXPORT_SYMBOL(bmi320_regmap_config);

struct X_Y_Z {
	int X;
	int Y;
	int Z;
};

int bmi320_res;
unsigned int bmi320_data;
int bmi320_enable;

static struct bmi320_regs bmi320_regs[] = {
	[BMI320_ACCEL] = {
		.data	= BMI320_REG_DATA_ACCEL_XOUT_L,
		.config	= BMI320_REG_ACCEL_CONFIG,
		.config_odr_mask = BMI320_ACCEL_CONFIG_ODR_MASK,
		.config_bwp_mask = BMI320_ACCEL_CONFIG_BWP_MASK,
		.range	= BMI320_REG_ACCEL_RANGE,
		.pmu_cmd_normal = BMI320_CMD_ACCEL_PM_NORMAL,
		.pmu_cmd_suspend = BMI320_CMD_ACCEL_PM_SUSPEND,
	},
	[BMI320_GYRO] = {
		.data	= BMI320_REG_DATA_GYRO_XOUT_L,
		.config	= BMI320_REG_GYRO_CONFIG,
		.config_odr_mask = BMI320_GYRO_CONFIG_ODR_MASK,
		.config_bwp_mask = BMI320_GYRO_CONFIG_BWP_MASK,
		.range	= BMI320_REG_GYRO_RANGE,
		.pmu_cmd_normal = BMI320_CMD_GYRO_PM_NORMAL,
		.pmu_cmd_suspend = BMI320_CMD_GYRO_PM_SUSPEND,
	},
};

static unsigned long bmi320_pmu_time[] = {
	[BMI320_ACCEL] = BMI320_ACCEL_PMU_MIN_USLEEP,
	[BMI320_GYRO] = BMI320_GYRO_PMU_MIN_USLEEP,
};

static const struct bmi320_scale bmi320_accel_scale[] = {
	{ BMI320_ACCEL_RANGE_2G, 598},
	{ BMI320_ACCEL_RANGE_4G, 1197},
	{ BMI320_ACCEL_RANGE_8G, 2394},
	{ BMI320_ACCEL_RANGE_16G, 4788},
};

static const struct bmi320_scale bmi320_gyro_scale[] = {
	{ BMI320_GYRO_RANGE_2000DPS, 1065},
	{ BMI320_GYRO_RANGE_1000DPS, 532},
	{ BMI320_GYRO_RANGE_500DPS, 266},
	{ BMI320_GYRO_RANGE_250DPS, 133},
	{ BMI320_GYRO_RANGE_125DPS, 66},
};

struct bmi320_scale_item {
	const struct bmi320_scale *tbl;
	int num;
};

static const struct  bmi320_scale_item bmi320_scale_table[] = {
	[BMI320_ACCEL] = {
		.tbl	= bmi320_accel_scale,
		.num	= ARRAY_SIZE(bmi320_accel_scale),
	},
	[BMI320_GYRO] = {
		.tbl	= bmi320_gyro_scale,
		.num	= ARRAY_SIZE(bmi320_gyro_scale),
	},
};

static const struct bmi320_odr bmi320_accel_odr[] = {
	{0x01, 0, 781250},
	{0x02, 1, 562500},
	{0x03, 3, 125000},
	{0x04, 6, 250000},
	{0x05, 12, 500000},
	{0x06, 25, 0},
	{0x07, 50, 0},
	{0x08, 100, 0},
	{0x09, 200, 0},
	{0x0A, 400, 0},
	{0x0B, 800, 0},
	{0x0C, 3200, 0},
};

static const struct bmi320_odr bmi320_gyro_odr[] = {
	{0x06, 25, 0},
	{0x07, 50, 0},
	{0x08, 100, 0},
	{0x09, 200, 0},
	{0x0A, 400, 0},
	{0x0B, 800, 0},
	{0x0C, 3200, 0},
	{0x0D, 3200, 0},
};

struct bmi320_odr_item {
	const struct bmi320_odr *tbl;
	int num;
};

struct bmi320_data *bmi_data;

static const struct  bmi320_odr_item bmi320_odr_table[] = {
	[BMI320_ACCEL] = {
		.tbl	= bmi320_accel_odr,
		.num	= ARRAY_SIZE(bmi320_accel_odr),
	},
	[BMI320_GYRO] = {
		.tbl	= bmi320_gyro_odr,
		.num	= ARRAY_SIZE(bmi320_gyro_odr),
	},
};

static const struct iio_chan_spec bmi320_channels[] = {
	BMI320_CHANNEL(IIO_ACCEL, X, BMI320_SCAN_ACCEL_X),
	BMI320_CHANNEL(IIO_ACCEL, Y, BMI320_SCAN_ACCEL_Y),
	BMI320_CHANNEL(IIO_ACCEL, Z, BMI320_SCAN_ACCEL_Z),
	BMI320_CHANNEL(IIO_ANGL_VEL, X, BMI320_SCAN_GYRO_X),
	BMI320_CHANNEL(IIO_ANGL_VEL, Y, BMI320_SCAN_GYRO_Y),
	BMI320_CHANNEL(IIO_ANGL_VEL, Z, BMI320_SCAN_GYRO_Z),
	IIO_CHAN_SOFT_TIMESTAMP(BMI320_SCAN_TIMESTAMP),
};

static enum bmi320_sensor_type bmi320_to_sensor(enum iio_chan_type iio_type)
{
	switch (iio_type) {
	case IIO_ACCEL:
		return BMI320_ACCEL;
	case IIO_ANGL_VEL:
		return BMI320_GYRO;
	default:
		return -EINVAL;
	}
}

int bmi320_write(unsigned int reg, unsigned int val) {
	int ret;
	unsigned int data = val;
	
	ret = regmap_raw_write(bmi_data->regmap, reg, &data, 4);
	if (ret < 0)
		return ret;
	return ret;
}

int bmi320_read(unsigned int reg, unsigned int *val) {
	int ret;
	ret = regmap_raw_read(bmi_data->regmap, reg, val, 4);
	if (ret < 0)
		return ret;
	*val = (*val >> 8) & 0xFFFF; 
	return ret;
}

int bmi320_read_fifo(u8 *buf, u16 *out_buf, const int reg,const int size)
{
	int ret;
	int i,j;

    // Read starts from the time dummy is sent, so size+1 read is required.
	ret = regmap_bulk_read(bmi_data->regmap, reg, buf, size + 1);
	if (ret)
		return ret;

	for (i = 0, j = 0; j < size; i += 2) {
		out_buf[j++] = buf[i] | buf[i+3]<<8;
	}

	return 0;
}

static
int bmi320_set_mode(struct bmi320_data *data, enum bmi320_sensor_type t,
		    bool mode)
{
	int ret;
	u8 cmd;

	if (mode)
		cmd = bmi320_regs[t].pmu_cmd_normal;
	else
		cmd = bmi320_regs[t].pmu_cmd_suspend;

	ret = bmi320_write(BMI320_REG_CMD, cmd);
	if (ret < 0)
		return ret;

	usleep_range(bmi320_pmu_time[t], bmi320_pmu_time[t] + 1000);

	return 0;
}

static
int bmi320_set_scale(struct bmi320_data *data, enum bmi320_sensor_type t,
		     int uscale)
{
	int i;

	for (i = 0; i < bmi320_scale_table[t].num; i++)
		if (bmi320_scale_table[t].tbl[i].uscale == uscale)
			break;

	if (i == bmi320_scale_table[t].num)
		return -EINVAL;

	return bmi320_write(bmi320_regs[t].range,
			    bmi320_scale_table[t].tbl[i].bits);
}

static
int bmi320_get_scale(struct bmi320_data *data, enum bmi320_sensor_type t,
		     int *uscale)
{
	int i, ret;
	unsigned int val;

	ret = bmi320_read(bmi320_regs[t].range, &val);
	if (ret < 0)
		return ret;

	for (i = 0; i < bmi320_scale_table[t].num; i++)
		if (bmi320_scale_table[t].tbl[i].bits == val) {
			*uscale = bmi320_scale_table[t].tbl[i].uscale;
			return 0;
		}

	return -EINVAL;
}

static int bmi320_get_data(struct bmi320_data *data, int chan_type,
			   int axis, int *val)
{
	u8 reg;
	int ret;
	__le16 sample;
	enum bmi320_sensor_type t = bmi320_to_sensor(chan_type);

	reg = bmi320_regs[t].data + (axis - IIO_MOD_X) * sizeof(__le16);

	ret = regmap_bulk_read(data->regmap, reg, &sample, sizeof(__le16));
	if (ret < 0)
		return ret;

	*val = sign_extend32(le16_to_cpu(sample), 15);

	return 0;
}

static
int bmi320_set_odr(struct bmi320_data *data, enum bmi320_sensor_type t,
		   int odr, int uodr)
{
	int i;

	for (i = 0; i < bmi320_odr_table[t].num; i++)
		if (bmi320_odr_table[t].tbl[i].odr == odr &&
		    bmi320_odr_table[t].tbl[i].uodr == uodr)
			break;

	if (i >= bmi320_odr_table[t].num)
		return -EINVAL;

	return regmap_update_bits(data->regmap,
				  bmi320_regs[t].config,
				  bmi320_regs[t].config_odr_mask,
				  bmi320_odr_table[t].tbl[i].bits);
}

static int bmi320_get_odr(struct bmi320_data *data, enum bmi320_sensor_type t,
			  int *odr, int *uodr)
{
	int i, ret;
	unsigned int val;

	ret = bmi320_read(bmi320_regs[t].config, &val);
	if (ret < 0)
		return ret;

	val &= bmi320_regs[t].config_odr_mask;

	for (i = 0; i < bmi320_odr_table[t].num; i++)
		if (val == bmi320_odr_table[t].tbl[i].bits)
			break;

	if (i >= bmi320_odr_table[t].num)
		return -EINVAL;

	*odr = bmi320_odr_table[t].tbl[i].odr;
	*uodr = bmi320_odr_table[t].tbl[i].uodr;

	return 0;
}

static int bmi320_read_raw(struct iio_dev *indio_dev,
			   struct iio_chan_spec const *chan,
			   int *val, int *val2, long mask)
{
	int ret;
	struct bmi320_data *data = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		ret = bmi320_get_data(data, chan->type, chan->channel2, val);
		if (ret < 0)
			return ret;
		return IIO_VAL_INT;
	case IIO_CHAN_INFO_SCALE:
		*val = 0;
		ret = bmi320_get_scale(data,
				       bmi320_to_sensor(chan->type), val2);
		return ret < 0 ? ret : IIO_VAL_INT_PLUS_MICRO;
	case IIO_CHAN_INFO_SAMP_FREQ:
		ret = bmi320_get_odr(data, bmi320_to_sensor(chan->type),
				     val, val2);
		return ret < 0 ? ret : IIO_VAL_INT_PLUS_MICRO;
	default:
		return -EINVAL;
	}

	return 0;
}

static int bmi320_write_raw(struct iio_dev *indio_dev,
			    struct iio_chan_spec const *chan,
			    int val, int val2, long mask)
{
	struct bmi320_data *data = iio_priv(indio_dev);

	switch (mask) {
	case IIO_CHAN_INFO_SCALE:
		return bmi320_set_scale(data,
					bmi320_to_sensor(chan->type), val2);
		break;
	case IIO_CHAN_INFO_SAMP_FREQ:
		return bmi320_set_odr(data, bmi320_to_sensor(chan->type),
				      val, val2);
	default:
		return -EINVAL;
	}

	return 0;
}

static
IIO_CONST_ATTR(in_accel_sampling_frequency_available,
	       "0.78125 1.5625 3.125 6.25 12.5 25 50 100 200 400 800 3200");
static
IIO_CONST_ATTR(in_anglvel_sampling_frequency_available,
	       "25 50 100 200 400 800 3200 3200");
static
IIO_CONST_ATTR(in_accel_scale_available,
	       "0.000598 0.001197 0.002394 0.004788");
static
IIO_CONST_ATTR(in_anglvel_scale_available,
	       "0.001065 0.000532 0.000266 0.000133 0.000066");

static ssize_t bmi320_init_show(struct device *dev,
	struct device_attribute *attr, char *buf)
{
	return snprintf(buf, 100, "bmi320_enable:%d\n",bmi320_enable);
}

static ssize_t bmi320_init_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	int bmi320_init_data;
	int ret = 0;
	if (kstrtoint(buf, 10, &bmi320_init_data))
		return -EINVAL;
	if (bmi320_init_data == 1) {
		ret = bmi320_write(BMI3_ACC_CONF_ADDR, 0x4019);
		if (ret)
			return ret;
		ret = bmi320_write(BMI3_GYR_CONF_ADDR, 0x4039);
		if (ret)
			return ret;
		ret = bmi320_write(BMI3_INT_MAP2_FEAT_ADDR, 0x0400);
		if (ret)
			return ret;
		ret = bmi320_write(BMI3_FIFO_CONF_ADDR, 0x0E00);
		if (ret)
			return -EINVAL;
	}

	return count;
}

static IIO_DEVICE_ATTR(
						bmi320_init,
						0644,
						bmi320_init_show,
						bmi320_init_store,
						0);

static ssize_t bmi320_read_show(struct device *dev,
	struct device_attribute *attr, char *buf)
{
    int ret = 0;
	unsigned int rxbuf;
	ret = bmi320_read(bmi320_res, &rxbuf);
	if (ret)
		return ret;

	return snprintf(buf, 100, "bmi320_res 0x%02x rxbuf0:0x%04x\n",
	bmi320_res,rxbuf);
}

static ssize_t bmi320_read_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	if (kstrtoint(buf, 10, &bmi320_res))
		return -EINVAL;
	return count;
}

static IIO_DEVICE_ATTR(
						bmi320_read,
						0644,
						bmi320_read_show,
						bmi320_read_store,
						0);

static ssize_t bmi320_write_show(struct device *dev,
	struct device_attribute *attr, char *buf)
{
	return snprintf(buf, 100, "bmi320_data %d",bmi320_data);
}

static ssize_t bmi320_write_store(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	int ret, data;

	if (kstrtoint(buf, 10, &data))
		return -EINVAL;

	bmi320_data = data;

	ret = bmi320_write(bmi320_res, bmi320_data);
	if (ret)
		return ret;

	return count;
}

static IIO_DEVICE_ATTR(
						bmi320_write,
						0644,
						bmi320_write_show,
						bmi320_write_store,
						0);

static struct attribute *bmi320_attrs[] = {
	&iio_const_attr_in_accel_sampling_frequency_available.dev_attr.attr,
	&iio_const_attr_in_anglvel_sampling_frequency_available.dev_attr.attr,
	&iio_const_attr_in_accel_scale_available.dev_attr.attr,
	&iio_const_attr_in_anglvel_scale_available.dev_attr.attr,
	&iio_dev_attr_bmi320_init.dev_attr.attr,
	&iio_dev_attr_bmi320_read.dev_attr.attr,
	&iio_dev_attr_bmi320_write.dev_attr.attr,
	NULL,
};

static const struct attribute_group bmi320_attrs_group = {
	.attrs = bmi320_attrs,
};
static const struct iio_info bmi320_info = {
	// .driver_module = THIS_MODULE,
	.read_raw = bmi320_read_raw,
	.write_raw = bmi320_write_raw,
	.attrs = &bmi320_attrs_group,
};

static const char *bmi320_match_acpi_device(struct device *dev)
{
	const struct acpi_device_id *id;

	id = acpi_match_device(dev->driver->acpi_match_table, dev);
	if (!id)
		return NULL;

	return dev_name(dev);
}

static int bmi320_setup(struct bmi320_data *data)
{
    int ret = 0;
	// int test_buf;
    // unsigned int rxbuf = 0;
	// unsigned int acc_data[2] = {0 , 0};

    ret |= bmi320_write(BMI3_FEATURE_IO_STATUS_ADDR, 0x0001);

    ret |= bmi320_write(BMI3_FEATURE_IO2_ADDR, 0x012C);

    ret |= bmi320_write(BMI3_FEATURE_CTRL_ADDR, 0x0001);

    ret |= bmi320_write(BMI3_FIFO_CONF_ADDR, 0x0000);

    ret |= bmi320_write(BMI3_FIFO_WTM_ADDR, 0x0003);

    ret |= bmi320_write(BMI3_INT_MAP2_FEAT_ADDR, 0x5000);

    ret |= bmi320_write(BMI3_INT_IO_CTRL_ADDR, 0x0505);

    ret |= bmi320_write(BMI3_ACC_CONF_ADDR, 0x0028);

    ret |= bmi320_write(BMI3_GYR_CONF_ADDR, 0x0048);

    ret |= bmi320_write(BMI3_FEATURE_IO0_ADDR, 0x0038);

    ret |= bmi320_write(BMI3_FEATURE_IO_STATUS_ADDR, 0x0001);

    if (ret < 0)
        return ret;
    return 0;
}

static int bmi320_chip_init(struct bmi320_data *data, bool use_spi)
{
	int ret;
	unsigned int val;
	// int rxbuf = 0;
	int txbuf = 0;
	struct device *dev = regmap_get_device(data->regmap);

	txbuf = 0xDEAF;
	ret = bmi320_write(BMI320_REG_CMD, txbuf);
	if (ret < 0)
		return ret;

	usleep_range(BMI320_SOFTRESET_USLEEP, BMI320_SOFTRESET_USLEEP + 1);

	ret = bmi320_read(BMI320_REG_CHIP_ID, &val);
	if (ret < 0) {
		dev_err(dev, "Error reading chip id\n");
		return ret;
	}
	if (val != BMI320_CHIP_ID_VAL_0 && val != BMI320_CHIP_ID_VAL_1) {
		dev_err(dev, "Wrong chip id, got %x expected %x\n",
			val, BMI320_CHIP_ID_VAL_0);
		//return -ENODEV;
	}

	ret = bmi320_setup(data);
	if (ret < 0) {
		dev_err(dev, "Error bmi320_setup\n");
		return ret;
	}

	ret = bmi320_write(BMI3_ACC_CONF_ADDR, 0x4027);
	if (ret)
		return ret;
	ret = bmi320_write(BMI3_GYR_CONF_ADDR, 0x402B);
	if (ret)
		return ret;

	return 0;
}

static void bmi320_chip_uninit(struct bmi320_data *data)
{
	bmi320_set_mode(data, BMI320_GYRO, false);
	bmi320_set_mode(data, BMI320_ACCEL, false);
}

int bmi320_core_probe(struct spi_device *spi, struct regmap *regmap,
		      const char *name, bool use_spi)
{
	struct iio_dev *indio_dev;
    struct device *dev = &spi->dev;
	int ret;

	indio_dev = devm_iio_device_alloc(dev, sizeof(*bmi_data));
	if (!indio_dev)
		return -ENOMEM;

	bmi_data = iio_priv(indio_dev);
    bmi_data->spi = spi;
	dev_set_drvdata(&bmi_data->spi->dev, indio_dev);
	bmi_data->regmap = regmap;

	ret = bmi320_chip_init(bmi_data, use_spi);
	if (ret < 0)
		return ret;

	if (!name && ACPI_HANDLE(dev))
		name = bmi320_match_acpi_device(dev);

	indio_dev->dev.parent = &bmi_data->spi->dev;
	indio_dev->channels = bmi320_channels;
	indio_dev->num_channels = ARRAY_SIZE(bmi320_channels);
	indio_dev->name = BMI320_DEV_NAME;
	indio_dev->modes = INDIO_BUFFER_TRIGGERED;
	indio_dev->info = &bmi320_info;

	ret = iio_triggered_buffer_setup(indio_dev, bmi320_irq_handler,
					 bmi320_read_fifo_fn, NULL);
	if (ret) {
		dev_err(&bmi_data->spi->dev, " configure buffer fail %d\n",
				ret);
	}
	ret = bmi320_probe_trigger(indio_dev);
	if (ret) {
		dev_err(&bmi_data->spi->dev, "trigger probe fail %d\n", ret);
		goto buffer_cleanup;
	}

	INIT_KFIFO(bmi_data->timestamps);
	spin_lock_init(&bmi_data->time_stamp_lock);

	ret = iio_device_register(indio_dev);
	if (ret < 0)
		goto buffer_cleanup;

	return 0;
buffer_cleanup:
	iio_triggered_buffer_cleanup(indio_dev);
	iio_device_free(indio_dev);
	gpio_free(bmi_data->gpio);
// uninit:
	bmi320_chip_uninit(bmi_data);
	return ret;
}
EXPORT_SYMBOL_GPL(bmi320_core_probe);

void bmi320_core_remove(struct device *dev)
{
	struct iio_dev *indio_dev = dev_get_drvdata(dev);
	struct bmi320_data *data = iio_priv(indio_dev);

	iio_device_unregister(indio_dev);
	iio_triggered_buffer_cleanup(indio_dev);
	bmi320_chip_uninit(data);
}
EXPORT_SYMBOL_GPL(bmi320_core_remove);

MODULE_DESCRIPTION("Bosch BMI320 driver");
MODULE_LICENSE("GPL v2");

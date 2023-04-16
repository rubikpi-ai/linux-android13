#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/spi/spi.h>
#include <linux/regmap.h>
#include <linux/acpi.h>

#include "bmi320.h"


static int of_populate_bmi320_dt(struct spi_device *spi)
{
	int result = MPU_SUCCESS;
    int gpio;

	/* use client device irq */
	gpio = of_get_named_gpio(spi->dev.of_node,
			"invensense,accel-gpio", 0);
	result = gpio_is_valid(gpio);
	if (!result) {
		pr_err("gpio_is_valid %d failed\n", gpio);
		return -MPU_FAIL;
	}

	result = gpio_request(gpio, "bmi320-irq");
	if (result) {
		pr_err("gpio_request failed\n");
		return -MPU_FAIL;
	}

	result = gpio_direction_input(gpio);
	if (result) {
		pr_err("gpio_direction_input failed\n");
		return -MPU_FAIL;
	}

	spi->irq = gpio_to_irq(gpio);
	if (spi->irq < 0) {
		pr_err("gpio_to_irq failed\n");
		return -MPU_FAIL;
	}

	return MPU_SUCCESS;
}

static int bmi320_spi_probe(struct spi_device *spi)
{
	struct regmap *regmap;
    int result = MPU_SUCCESS;
	const struct spi_device_id *id = spi_get_device_id(spi);

	result = of_populate_bmi320_dt(spi);
	if (result)
		return result;
	regmap = devm_regmap_init_spi(spi, &bmi320_regmap_config);
	if (IS_ERR(regmap)) {
		dev_err(&spi->dev, "Failed to register spi regmap %d\n",
			(int)PTR_ERR(regmap));
		return PTR_ERR(regmap);
	}
	return bmi320_core_probe(spi, regmap, id->name, true);
}

static int bmi320_spi_remove(struct spi_device *spi)
{
	bmi320_core_remove(&spi->dev);

	return 0;
}

static int bmi320_suspend(struct device *dev)
{
	return 0;
}

static int bmi320_resume(struct device *dev)
{
	return 0;
}

static const struct dev_pm_ops bmi320_pm_ops = {
	.resume		=	bmi320_resume,
	.suspend	=	bmi320_suspend,
};

static const struct of_device_id bmi320_match_table[] = {
	{.compatible = "Bosch,bmi320"},
	{}
};
MODULE_DEVICE_TABLE(of, bmi320_match_table);

static const struct spi_device_id bmi320_id[] = {
	{"bmi320", 0},
	{}
};

static struct spi_driver bmi320_spi_driver = {
	.probe		=	bmi320_spi_probe,
	.remove		=	bmi320_spi_remove,
	.id_table	=	bmi320_id,
	.driver = {
		.owner	=	THIS_MODULE,
		.name	=	"bosch-bmi320",
		.of_match_table = bmi320_match_table,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,
		.pm = &bmi320_pm_ops,
	},
};

module_spi_driver(bmi320_spi_driver);

MODULE_DESCRIPTION("bmi320 IMU driver");
MODULE_LICENSE("GPL v2");
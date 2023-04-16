#include <linux/spi/spi.h>
#include <linux/sched/rt.h>
#include <linux/delay.h>
#include "bmi320.h"

static const struct iio_trigger_ops bmi320_trigger_ops = {
	// .owner = THIS_MODULE,
};

int bmi320_validate_trigger(struct iio_dev *indio_dev,
					struct iio_trigger *trig)
{
	struct bmi320_data *st = iio_priv(indio_dev);

	if (st->trig != trig)
		return -EINVAL;

	return 0;
}

int bmi320_probe_trigger(struct iio_dev *indio_dev)
{
	int ret;
	struct bmi320_data *st = iio_priv(indio_dev);

	st->trig = iio_trigger_alloc("%s-dev%d",
					indio_dev->name,
					indio_dev->id);
	if (st->trig == NULL) {
		ret = -ENOMEM;
		goto error_ret;
	}

	ret = request_irq(st->spi->irq, &iio_trigger_generic_data_rdy_poll,
				IRQF_TRIGGER_RISING,
				"bosch_bmi320",
				st->trig);
	if (ret) {
		pr_err("request_irq failed\n");
		goto error_free_trig;
	}
	st->trig->dev.parent = &st->spi->dev;
	st->trig->ops = &bmi320_trigger_ops;
	iio_trigger_set_drvdata(st->trig, indio_dev);
	ret = iio_trigger_register(st->trig);
	if (ret) {
		pr_err("iio_trigger_register failed\n");
		goto error_free_irq;
	}
	indio_dev->trig = st->trig;

	return 0;

error_free_irq:
	free_irq(st->spi->irq, st->trig);
error_free_trig:
	iio_trigger_free(st->trig);
error_ret:
	return ret;
}

void bmi320_remove_trigger(struct bmi320_data *st)
{
	iio_trigger_unregister(st->trig);
	free_irq(st->spi->irq, st->trig);
	iio_trigger_free(st->trig);
}

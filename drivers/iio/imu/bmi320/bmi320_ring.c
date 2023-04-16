/*
 * Copyright (c) 2018, The Linux Foundation. All rights reserved.
 *
 * Copyright (C) 2012 Invensense, Inc.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/err.h>
#include <linux/delay.h>
#include <linux/sysfs.h>
#include <linux/jiffies.h>
#include <linux/irq.h>
#include <linux/interrupt.h>
#include <linux/kfifo.h>
#include <linux/poll.h>
#include <linux/spi/spi.h>
#include "bmi320.h"

#define combine_8_to_16(upper, lower)  ((_upper << 8) | _lower)
#define FIFO_READ_SIZE 7

// static void inv_clear_kfifo(struct bmi320_data *st)
// {
// 	unsigned long flags;

// 	/* Take the spin lock sem to avoid interrupt kick in */
// 	spin_lock_irqsave(&st->time_stamp_lock, flags);
// 	kfifo_reset(&st->timestamps);
// 	spin_unlock_irqrestore(&st->time_stamp_lock, flags);
// }

irqreturn_t bmi320_irq_handler(int irq, void *p)
{
	struct iio_poll_func *pf = p;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct bmi320_data *st = iio_priv(indio_dev);
	s64 timestamp;

	timestamp = iio_get_time_ns(indio_dev);

	kfifo_in_spinlocked(&st->timestamps, &timestamp, 1,
				&st->time_stamp_lock);

	return IRQ_WAKE_THREAD;
}

irqreturn_t bmi320_read_fifo_fn(int irq, void *p)
{
	struct iio_poll_func *pf = p;
	struct iio_dev *indio_dev = pf->indio_dev;
	struct bmi320_data *data = iio_priv(indio_dev);
	u8 buf[(FIFO_READ_SIZE+1)*2];
	u16 out_buf[FIFO_READ_SIZE];
	int ret;
	s64 timestamp;
	
	mutex_lock(&indio_dev->mlock);
	ret = kfifo_out(&data->timestamps,
				&timestamp, 1);
	if (ret == 0)
		timestamp = 0;

	ret = bmi320_read_fifo(buf, out_buf, BMI3_ACC_X_ADDR, FIFO_READ_SIZE);
	if (ret)
		goto done;

	iio_push_to_buffers_with_timestamp(indio_dev, out_buf,
					   timestamp);
done:
	mutex_unlock(&indio_dev->mlock);
	iio_trigger_notify_done(indio_dev->trig);
	return IRQ_HANDLED;
}

/*
 * Copyright (c) 2016-2020, The Linux Foundation. All rights reserved.
 */
#define DEBUG
#include <linux/gpio.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/types.h>
#include <linux/ratelimit.h>
#include <linux/clk.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/spinlock.h>

typedef enum {
    SET_CONFIG = 0,
    SET_POLARITY,
    SET_OUT_VALUE,
    SET_INPUT_VALUE,
    GET_OUT_VALUE,
    GET_INPUT_VALUE
}tca64_cmd_type;

const char tca64_cmd[6] = {
    0x0c, 0x08, 0x04, 0x00, 0x04, 0x00
};

struct tca64_dts_parse
{
    int reg;
    int npins;
    int base;
}tca64_dts_parse;

struct tca64_private_data
{
    struct i2c_client *client;
    struct device       *dev;
    struct gpio_chip    chip;
    int reg;
    void __iomem		*request_flag;
    spinlock_t			lock; /* guards hw registers and orig table */
};

static void tca_gpio_set(struct gpio_chip *chip, unsigned int pin, int value);

static int tca64_read_byte(struct tca64_private_data *data, int port, tca64_cmd_type cmd_id)
{
    struct i2c_client *client = data->client;
    u8 i2c_wbyte = tca64_cmd[cmd_id];
    u8 i2c_rbyte = 0;
    struct i2c_msg msg[2] = {
        {
            .addr = client->addr,
            .flags = 0,
            .len = 1,
            .buf = &i2c_wbyte,
        },
        {
            .addr = client->addr,
            .flags = I2C_M_RD,
            .len = 1,
            .buf = &i2c_rbyte,
        }
    };
    if (i2c_transfer(client->adapter, msg, 2) != 2) {
        pr_err("i2c read failed\n");
        return -EIO;
    }
    return i2c_rbyte;
}

static int tca64_write_byte(struct tca64_private_data *data, int port, tca64_cmd_type cmd_id, u8 value)
{
    struct i2c_client *client = data->client;
    u8 i2c_wbyte[2] = {0};
    struct i2c_msg msg = {
        .addr = client->addr,
        .flags = 0,
        .len = 2,
        .buf = i2c_wbyte,
    };
    i2c_wbyte[0] = tca64_cmd[cmd_id]+port;
    i2c_wbyte[1] = value;
    if (i2c_transfer(client->adapter, &msg, 1) < 1) {
        pr_err("i2c write failed\n");
        return -EIO;
    }
    return 0;
}

#if 0
static int tca64_set_default(struct tca64_private_data *data)
{
    int ret = 0, i;
    for (i=0; i<3; i++) {
        ret = tca64_write_byte(data, i, SET_CONFIG, 0xff);
        if (ret < 0) {
            goto set_defalut_err;
        }
        ret = tca64_write_byte(data, i, SET_OUT_VALUE, 0x0);
        if (ret < 0) {
            goto set_defalut_err;
        }
    }
set_defalut_err:
    return ret;
}
#endif

static int tca_gpio_direction_input(struct gpio_chip *chip, unsigned int pin)
{
    struct tca64_private_data *data = gpiochip_get_data(chip);
    int ret = 0, port = 0, pin_num = 0, old_model = 0;
    port = pin/8;
    pin_num = pin%8;
    old_model = tca64_read_byte(data, port, SET_CONFIG);
    if (old_model < 0) {
        ret = old_model;
        goto set_direction_in_err;
    }
    ret = tca64_write_byte(data, port, SET_CONFIG, (u8)old_model|(0x01 << pin_num));
set_direction_in_err:
    return ret;
}

static int tca_gpio_direction_output(struct gpio_chip *chip, unsigned int pin, int val)
{
    struct tca64_private_data *data = gpiochip_get_data(chip);
    int ret = 0, port = 0, pin_num = 0, old_model = 0;

    port = pin/8;
    pin_num = pin%8;
    old_model = tca64_read_byte(data, port, SET_CONFIG);
    if (old_model < 0) {
        ret = old_model;
        goto set_direction_out_err;
    }
    ret = tca64_write_byte(data, port, SET_CONFIG, (u8)old_model&~(0x01 << pin_num));
    if (ret < 0) {
        goto set_direction_out_err;
    }
    tca_gpio_set(chip, pin, val);
set_direction_out_err:
    return ret;
}

static int tca_gpio_get(struct gpio_chip *chip, unsigned int pin)
{
    struct tca64_private_data *data = gpiochip_get_data(chip);
    int ret = 0, port = 0, pin_num = 0, value;
    port = pin/8;
    pin_num = pin%8;
    value = (u8)tca64_read_byte(data, port, GET_INPUT_VALUE)&(0x01 << pin_num);
    if (value<0) {
        ret = value;
        goto get_value_err;
    }
    return !!value;
get_value_err:
    return -1;
}

static void tca_gpio_set(struct gpio_chip *chip, unsigned int pin, int value)
{
    struct tca64_private_data *data = gpiochip_get_data(chip);
    int ret = 0, port = 0, pin_num = 0, old_value = 0, new_value = 0;

    port = pin/8;
    pin_num = pin%8;
    old_value = tca64_read_byte(data, port, GET_OUT_VALUE);
    if (old_value < 0) {
        ret = old_value;
        dev_err(data->dev, "set pin %d error", pin);
        goto set_value_err;
    }
    if (value) {
        new_value = old_value | (0x01 << pin_num);
    }else {
        new_value = old_value & ~(0x01 << pin_num);
    }
    ret = tca64_write_byte(data, port, SET_OUT_VALUE, new_value);
    if (old_value < 0) {
        dev_err(data->dev, "set pin %d error", pin);
        goto set_value_err;
    }
set_value_err:
    return;
}

static int tca_gpio_request(struct gpio_chip *chip, unsigned offset)
{
    struct tca64_private_data *data = gpiochip_get_data(chip);
    char *flag_array;
    int ret = 0;

    flag_array = (char *)(data->request_flag);
    if (flag_array[offset]) {
        ret = -1;
    } else {
        flag_array[offset] = 1;
    }
    pr_debug("Requested gpio %d\n", offset);
    return ret;
}

static void tca_gpio_free(struct gpio_chip *chip, unsigned offset)
{
    struct tca64_private_data *data = gpiochip_get_data(chip);
    char *flag_array;
    flag_array = (char *)(data->request_flag);
    flag_array[offset] = 0;
    pr_debug("Freed gpio %d\n", offset);
}

static int tca_of_xlate(struct gpio_chip *chip, const struct of_phandle_args *spec, u32 *flags)
{
    pr_debug("tca arg: %d %d", spec->args[0], spec->args[1]);
    if (chip->of_gpio_n_cells != 1) {
        WARN_ON(1);
        return -EINVAL;
    }
    if (flags)
        *flags = spec->args[1];
    return spec->args[0];
}

static const struct gpio_chip tca_gpio_template = {
    .label			= "tca GPIO",
    .owner			= THIS_MODULE,
    .direction_input	= tca_gpio_direction_input,
    .direction_output	= tca_gpio_direction_output,
    .get			= tca_gpio_get,
    .set			= tca_gpio_set,
    .request		= tca_gpio_request,
    .free			= tca_gpio_free,
    .of_xlate		= tca_of_xlate,
};

static int tca_state = 0;

int get_tca_state(void)
{
    return tca_state;
}
EXPORT_SYMBOL(get_tca_state);

static int tca_gpio_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
    int ret = 0;
    struct tca64_private_data *data;
    struct device *dev = &client->dev;
    dev_info(dev, "tca_gpio register begin:");
    if (!client || !client->dev.of_node) {
        pr_err("invalid input\n");
        return -EINVAL;
    }
    if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
        pr_err("device doesn't support I2C\n");
        return -ENODEV;
    }
    ret = of_property_read_u32(dev->of_node, "reg", &tca64_dts_parse.reg);
    if (ret < 0) {
        dev_err(dev, "missing base address\n");
        return ret;
    }
    ret = of_property_read_u32(dev->of_node, "thundercomm,gpios-count", &tca64_dts_parse.npins);
    if (ret < 0)
        return ret;
    ret = of_property_read_u32(dev->of_node, "thundercomm,gpios-base", &tca64_dts_parse.base);
    if (ret < 0)
        return ret;
    //test
    dev_err(dev, "client addr = %d\n", client->addr);
    data = devm_kzalloc(dev, sizeof(*data), GFP_KERNEL);
    data->request_flag = devm_kzalloc(dev, sizeof(char)*tca64_dts_parse.npins, GFP_KERNEL);
    memset(data->request_flag, 0, sizeof(char)*tca64_dts_parse.npins);
    data->dev = dev;
    data->client = client;
    data->chip = tca_gpio_template;
    data->chip.base = tca64_dts_parse.base;
    data->chip.ngpio = tca64_dts_parse.npins;
    data->chip.of_gpio_n_cells = 1;
    data->chip.parent = dev;
    data->reg = tca64_dts_parse.reg;
    i2c_set_clientdata(client, data);
    ret = gpiochip_add_data(&data->chip, data);
    if (ret) {
        dev_err(dev, "can't add gpio chip\n");
        goto err_chip;
    }
#if 0
    ret = tca64_set_default(data);
    if (ret) {
        dev_err(dev, "can't set tca64\n");
        goto err_chip;
    }
    spin_lock_init(&data->lock);
#endif
    dev_info(dev, "tca_gpio register successful");
    tca_state = 1;
    return 0;
err_chip:
    gpiochip_remove(&data->chip);
    return ret;
}

static int tca_gpio_remove(struct i2c_client *client)
{
    struct tca64_private_data *data = i2c_get_clientdata(client);
    gpiochip_remove(&data->chip);
    return 0;
}

static struct i2c_device_id tca64_id[] = {
    { "tca64", 0},
    {}
};

static const struct of_device_id tca_gpio_of_match[] = {
    { .compatible = "thundercomm,tca-gpio" }, /* Generic */
    { },
};

int tca_gpio_suspend(struct device *dev)
{
    int ret = 0;
    return ret;
}

int tca_gpio_resume(struct device *dev)
{
    return 0;
}

int tca_gpio_runtime_resume(struct device *dev)
{
    int ret = 0;
    return ret;
}

int tca_gpio_runtime_suspend(struct device *dev)
{
    return 0;
}

static const struct dev_pm_ops tca_gpio_dev_pm_ops = {
    SET_SYSTEM_SLEEP_PM_OPS(
            tca_gpio_suspend,
            tca_gpio_resume
            )
        SET_RUNTIME_PM_OPS(
                tca_gpio_runtime_suspend,
                tca_gpio_runtime_resume,
                NULL
                )
};

static struct i2c_driver tca_gpio_driver = {
    .driver = {
        .name = "thundercomm-tca-gpio",
        .owner = THIS_MODULE,
        .pm = &tca_gpio_dev_pm_ops,
        .of_match_table = tca_gpio_of_match,
        .suppress_bind_attrs = true,
    },
    .probe = tca_gpio_probe,
    .remove = tca_gpio_remove,
    .id_table = tca64_id,	
};

module_i2c_driver(tca_gpio_driver);
MODULE_DESCRIPTION("thundercomm TCA64 GPIO pin control driver");
MODULE_LICENSE("GPL v2");

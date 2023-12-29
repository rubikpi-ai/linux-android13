#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/types.h>
#include <linux/i2c.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/of_gpio.h>
#include <linux/pm.h>
#include <linux/pm_runtime.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/input.h>

struct i2c_client *i2c_client;
int val[2];
int vddi_gpio = 0, enp_gpio = 0;

static int aw37501_write(struct i2c_client *i2c_client, u8 reg, u8 val)
{
	int ret = 0;
	u8 buf[2] = {reg, val};
	struct i2c_msg msg = {
		.addr = i2c_client->addr,
		.flags = 0,
		.len = 2,
		.buf = buf,
	};
	ret = i2c_transfer(i2c_client->adapter, &msg, 1);
	if (ret < 1) {
		pr_err("aw37501 i2c write failed, ret=%d, reg=%d, val=%d\n",
			ret, reg, val);
		return -EIO;
	}
	return 0;
}

static int aw37501_probe(struct i2c_client *client, const struct i2c_device_id *id)
{

	int ret = 0;

	pr_err("%s:%d:client->addr = %d\n", __func__, __LINE__, client->addr);
	if (!client->dev.of_node) {
		printk(KERN_ERR "%s invalid argument\n", __func__);
		return -EINVAL;
	}

	pr_err("%s: %d: lcd start power on\n", __func__, __LINE__);

	vddi_gpio = of_get_named_gpio(client->dev.of_node, "vddi-gpio", 0);
	if (!gpio_is_valid(vddi_gpio)) {
		pr_err("vddi_gpio %s, %d: charge_gpio not specified\n", __func__, __LINE__);
		return -EINVAL;
	}else{
		pr_err("vddi_gpio %s, %d: charge_gpio %d SUCCESS\n", __func__, __LINE__, vddi_gpio);
	}

	ret = gpio_request(vddi_gpio, "vddi_power");
	if (ret) {
		pr_err("vddi_gpio %s, %d: vddi gpio request fail! rc %d\n", __func__, __LINE__, ret);
	}else{
		pr_err("vddi_gpio %s, %d: *charge_gpio* %d SUCCESS\n", __func__, __LINE__, vddi_gpio);
	}

	gpio_direction_output(vddi_gpio, 1);

	msleep(5);

	enp_gpio = of_get_named_gpio(client->dev.of_node, "avdd-enp-gpio", 0);
	if (!gpio_is_valid(enp_gpio)) {
		pr_err("enp_gpio %s, %d: charge_gpio not specified\n", __func__, __LINE__);
		return -EINVAL;
	}else{
		pr_err("enp_gpio %s, %d: charge_gpio %d SUCCESS\n", __func__, __LINE__, enp_gpio);
	}

	ret = gpio_request(enp_gpio, "enp_power_burden");
	if (ret) {
		pr_err("enp_gpio %s, %d: enp_power gpio request fail! rc %d\n", __func__, __LINE__, ret);
	}else{
		pr_err("enp_gpio %s, %d: *charge_gpio* %d SUCCESS\n", __func__, __LINE__, enp_gpio);
	}

	gpio_direction_output(enp_gpio, 1);

	msleep(5);
	aw37501_write(client,0x00, 0x0F);
	msleep(5);
	aw37501_write(client,0x01, 0x0F);

	pr_err("%s: %d: lcd start power done\n", __func__, __LINE__);

	return ret;
}

static int aw37501_remove(struct i2c_client *client)
{
	i2c_set_clientdata(client, NULL);
	gpio_direction_output(enp_gpio, 0);
	printk("%s: remove aw37501 driver successfully", __func__);
	return 0;
}

static struct i2c_device_id aw37501_id[] = {
	{ "aw37501", 0 },
	{}
};

static const struct of_device_id aw37501_match_table[] = {
	{ .compatible = "awini,aw37501" },
	{}
};
MODULE_DEVICE_TABLE(of, aw37501_match_table);

static struct i2c_driver aw37501_driver = {
	.driver			= {
		.name		= "aw37501",
		.owner		= THIS_MODULE,
		.of_match_table = aw37501_match_table,
	},
	.probe			= aw37501_probe,
	.remove			= aw37501_remove,
	.id_table		= aw37501_id,
};

module_i2c_driver(aw37501_driver);
MODULE_DESCRIPTION("Set the aw37501 chip register to supply power to the LCD");
MODULE_LICENSE("GPL");
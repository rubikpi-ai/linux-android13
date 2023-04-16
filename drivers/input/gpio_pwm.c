/**
 * pwm_gpio.c create by lyn
*/
#include <linux/clk.h>
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/init.h>
#include <linux/platform_device.h>
#include <linux/pwm.h>
#include <linux/device.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/of_gpio.h>
#include <linux/of_device.h>



struct gpio_pwm_chip
{ 
    const char *desc;
    int gpio_no;
    int active_low;
	u64 period;
	u64 duty_cycle;
    struct pwm_chip chip;
    struct hrtimer gpio_pwm_timer;
    ktime_t kt;
    struct mutex lock;
};

struct gpio_pwms_data
{
	int npwms;
    struct gpio_pwm_chip pwms[0];
};

static struct gpio_pwm_chip *p_gloabl_gpio_pwm_chip = NULL;
static struct gpio_pwms_data *p_gloabl_gpio_pwms_data = NULL;
static enum hrtimer_restart    gpio_pwm_hrtimer_handler(struct hrtimer *timer);

static struct gpio_pwm_chip *pwm_chip_to_gpio_pwm_chip(struct pwm_chip *chip)
{
	return container_of(chip, struct gpio_pwm_chip, chip);
}

static struct gpio_pwm_chip *hrtimer_to_gpio_chip(struct hrtimer *timer)
{
	return container_of(timer, struct gpio_pwm_chip, gpio_pwm_timer);
}

static int request_gpio_pwm(struct pwm_chip *chip, struct pwm_device *pwm)
{
	printk("Call %s %d\n", __func__, __LINE__);
	return 0;
}

static void free_gpio_pwm(struct pwm_chip *chip, struct pwm_device *pwm)
{
	printk("Call %s %d\n", __func__, __LINE__);
}


static int apply_gpio_pwm(struct pwm_chip *chip, struct pwm_device *pwm,
			 const struct pwm_state *newstate)
{
    int ret = 0;
	struct gpio_pwm_chip *p_gpio_pwm = pwm_chip_to_gpio_pwm_chip(chip);
	struct pwm_state *last_pwm_state = &pwm->state;
	printk("Call %s %d: last enabled status %d new enabled status %d period %lld duty %lld\n", __func__, __LINE__, last_pwm_state->enabled, newstate->enabled,newstate->period, newstate->duty_cycle);

	mutex_lock(&p_gpio_pwm->lock);
	
	
	if (!newstate->enabled) {
		if (last_pwm_state->enabled) {
			hrtimer_cancel(&p_gpio_pwm->gpio_pwm_timer);
			gpio_set_value(p_gpio_pwm->gpio_no, 0);
			printk("Call %s %d: cancel timer\n", __func__, __LINE__);
		}
		goto end_mutex;
	}
	
	p_gpio_pwm->period = newstate->period;
	p_gpio_pwm->duty_cycle = newstate->duty_cycle;
	
	
	if (!last_pwm_state->enabled) {
		
		hrtimer_init(&p_gpio_pwm->gpio_pwm_timer,CLOCK_MONOTONIC,HRTIMER_MODE_REL);
		
        p_gpio_pwm->gpio_pwm_timer.function = gpio_pwm_hrtimer_handler;
        
        p_gpio_pwm->kt = ktime_set(0, p_gpio_pwm->period - p_gpio_pwm->duty_cycle);
        
        hrtimer_start(&p_gpio_pwm->gpio_pwm_timer,p_gpio_pwm->kt,HRTIMER_MODE_REL);
		printk("Call %s %d: Start timer, kt %lld\n", __func__, __LINE__, p_gpio_pwm->kt);
	}
	
end_mutex:
	mutex_unlock(&p_gpio_pwm->lock);
	
	return ret;
}

static const struct pwm_ops gpio_pwm_ops = {
	.request = request_gpio_pwm,
	.free = free_gpio_pwm,
	.apply = apply_gpio_pwm,
	.owner = THIS_MODULE,
};


static enum hrtimer_restart gpio_pwm_hrtimer_handler(struct hrtimer *timer)
{
	struct gpio_pwm_chip *p_gpio_pwm = hrtimer_to_gpio_chip(timer);
	int gpio_no = p_gpio_pwm->gpio_no;
    if (gpio_get_value(gpio_no) == 0)
    {
        
        if (p_gpio_pwm->duty_cycle != 0)
        {
        	
            gpio_set_value(gpio_no, 1);
            p_gpio_pwm->kt = ktime_set(0, p_gpio_pwm->duty_cycle);
            
        }

        hrtimer_forward_now(&p_gpio_pwm->gpio_pwm_timer, p_gpio_pwm->kt);
    }
    else
    {
    	
        if (p_gpio_pwm->duty_cycle != p_gpio_pwm->period)
        {
        	
            gpio_set_value(gpio_no, 0);
            p_gpio_pwm->kt = ktime_set(0, p_gpio_pwm->period - p_gpio_pwm->duty_cycle);

        }
        
        hrtimer_forward_now(&p_gpio_pwm->gpio_pwm_timer, p_gpio_pwm->kt);
    }

    return HRTIMER_RESTART;
}


static struct gpio_pwms_data * gpio_pwms_get_devtree_data(struct device *dev)
{
    int error;
    int i = 0;
    int npwms;
    struct device_node *node, *pp;
    struct gpio_pwm_chip *pwm;
    struct gpio_pwms_data *p_local_gpio_pwms_data;
    
    

    node = dev->of_node;
    if (!node){
        return NULL;
    }
    npwms = of_get_child_count(node);
    if (npwms == 0){
        return NULL;
    }
    p_local_gpio_pwms_data = devm_kzalloc(dev, sizeof(p_local_gpio_pwms_data->npwms) + npwms * sizeof(struct gpio_pwm_chip), GFP_KERNEL);
    if (!p_local_gpio_pwms_data)
    {
        error = -ENOMEM;
        goto err_out;
    }
	
    p_local_gpio_pwms_data->npwms = npwms;

    for_each_child_of_node(node, pp)
    {
        enum of_gpio_flags flags;
		
        if (!of_find_property(pp, "gpios", NULL))
        {
            p_local_gpio_pwms_data->npwms--;
            printk("Call %s %d: Found pwm without gpios\n", __func__, __LINE__);
            continue;
        }
		
        pwm = &p_local_gpio_pwms_data->pwms[i++];
        
        pwm->gpio_no = of_get_gpio_flags(pp, 0, &flags);
        printk("Call %s %d: pwm->gpio = %d,flags = %d", __func__, __LINE__, pwm->gpio_no,flags);
        if (pwm->gpio_no < 0)
        {
            error = pwm->gpio_no;
            if (error != -ENOENT)
            {
                if (error != -EPROBE_DEFER)
                    dev_err(dev,
                            "Failed to get gpio flags, error: %d\n",
                            error);
                return ERR_PTR(error);
            }
        }
        else
        {
            pwm->active_low = flags ;
        }
        
        pwm->desc = of_get_property(pp, "label", NULL);
    }

    if (p_local_gpio_pwms_data->npwms == 0)
    {
        error = -EINVAL;
        goto err_out;
    }
    return p_local_gpio_pwms_data;

err_out:
    return ERR_PTR(error);

}

static int gpio_pwm_probe(struct platform_device *pdev)
{
    int error = 0, i = 0;
    unsigned int gpio;
    struct device *dev = &pdev->dev;
    struct gpio_pwm_chip *p_gpio_pwm = NULL;
	
    p_gloabl_gpio_pwms_data = pdev->dev.platform_data;

    if (!p_gloabl_gpio_pwms_data)
    {
        p_gloabl_gpio_pwms_data = gpio_pwms_get_devtree_data(dev);
        if (IS_ERR(p_gloabl_gpio_pwms_data)){
            return PTR_ERR(p_gloabl_gpio_pwms_data);
        }
        if (!p_gloabl_gpio_pwms_data)
        {
            printk("Call %s %d: missing platform data\n", __func__, __LINE__);
            return -EINVAL;
        }
    }
	
    p_gloabl_gpio_pwm_chip = devm_kzalloc(dev, p_gloabl_gpio_pwms_data->npwms * sizeof(struct gpio_pwm_chip), GFP_KERNEL);
    if (!p_gloabl_gpio_pwm_chip)
    {
        printk("Call %s %d: no memory for gpio_pwm_chip data\n", __func__, __LINE__);
        return -ENOMEM;
    }
	
    memcpy(p_gloabl_gpio_pwm_chip, p_gloabl_gpio_pwms_data->pwms, p_gloabl_gpio_pwms_data->npwms * sizeof(struct gpio_pwm_chip));
	

    for (i = 0; i < p_gloabl_gpio_pwms_data->npwms; i++)
    {
		p_gpio_pwm = &p_gloabl_gpio_pwm_chip[i];
		mutex_init(&p_gpio_pwm->lock);
		p_gpio_pwm->chip.dev = dev;
       
        gpio = p_gpio_pwm->gpio_no;

        if(!gpio_is_valid(gpio)){
            printk("Call %s %d: debug:invalid gpio,gpio=0x%x\n", __func__, __LINE__,  gpio);
        }
        error = gpio_direction_output(gpio, !((p_gpio_pwm->active_low == OF_GPIO_ACTIVE_LOW) ? 0 : 1));
        if (error)
        {
            printk("Call %s %d: unable to set direction on gpio %u, err=%d\n", __func__, __LINE__, 
                gpio, error);
            return error;
        }
		
        error = devm_gpio_request(dev, gpio,p_gpio_pwm->desc);
        if (error)
        {
            printk("Call %s %d: unable to request gpio %u, err=%d\n", __func__, __LINE__, 
                    gpio, error);
			return error;
        }
        else
        {
            printk("Call %s %d: successed to request gpio\n", __func__, __LINE__);
        }
		
		p_gpio_pwm->chip.ops = &gpio_pwm_ops;
		p_gpio_pwm->chip.of_xlate = of_pwm_xlate_with_flags;
		p_gpio_pwm->chip.of_pwm_n_cells = 3;
		
		p_gpio_pwm->chip.base = -1;
		p_gpio_pwm->chip.npwm = 1;
		
		error = pwmchip_add(&p_gpio_pwm->chip);
		if (error < 0) {
			dev_err(&pdev->dev, "failed to add PWM chip: %d\n", error);
			return error;
		}
		printk("Call %s %d: New gpio_pwm 0x%lx, gpio %d\n", __func__, __LINE__, (unsigned long)p_gpio_pwm, gpio);
		
    }
	
	platform_set_drvdata(pdev, p_gpio_pwm);
	
    return error;
}

static int gpio_pwm_remove(struct platform_device *pdev)
{
    int i;
	struct gpio_pwm_chip *p_gpio_pwm = NULL;

	
    for (i = 0; i < p_gloabl_gpio_pwms_data->npwms; i++)
    {
		p_gpio_pwm = &p_gloabl_gpio_pwm_chip[i];
		pwmchip_remove(&p_gpio_pwm->chip);
		printk("Call %s %d: Remove gpio_pwm 0x%lx\n", __func__, __LINE__, (unsigned long)p_gpio_pwm);
	}
	
	return 0;
}

static struct of_device_id gpio_pwm_of_match[] =
{
	
    {.compatible = "gpio-pwms"},
    {},
};


static struct platform_driver gpio_pwm_driver =
{
    .probe = gpio_pwm_probe,
	.remove = gpio_pwm_remove,
    .driver = {
        .name = "gpio-pwms",
        .owner = THIS_MODULE,
        .of_match_table = of_match_ptr(gpio_pwm_of_match),
    }
};

module_platform_driver(gpio_pwm_driver);
MODULE_DEVICE_TABLE(of, gpio_pwm_of_match);
MODULE_DESCRIPTION("Module For GPIO PWM ");
MODULE_LICENSE("GPL");
/* end pwm_gpio.c */


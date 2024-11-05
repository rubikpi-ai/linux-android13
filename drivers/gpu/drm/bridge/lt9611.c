// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2018, The Linux Foundation. All rights reserved.
 * Copyright (c) 2019. Linaro Ltd
 */

#define DEBUG

#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/fs.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/gpio/consumer.h>
#include <linux/regmap.h>
#include <linux/interrupt.h>
#include <linux/component.h>
#include <linux/of_gpio.h>
#include <linux/of_graph.h>
#include <linux/of_irq.h>
#include <linux/regulator/consumer.h>
#include <drm/drm_probe_helper.h>
#include <drm/drmP.h>
#include <drm/drm_crtc_helper.h>
#include <linux/hdmi.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_edid.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_client.h>
#include <drm/drm_bridge.h>
#include <drm/drm_print.h>
#include <media/cec.h> /* Add CEC Support */
#include <media/cec-notifier.h>
#include <linux/string.h>
#include <linux/msm_ext_display.h>

#define EDID_SEG_SIZE 256
#define READ_BUF_MAX_SIZE 128
#define WRITE_BUF_MAX_SIZE 128
#define LT9611_4LANES	0

#define	MPEG_PKT_EN 0x01
#define	AIF_PKT_EN  0x02
#define SPD_PKT_EN	0x04
#define AVI_PKT_EN	0x08
#define UD1_PKT_EN	0x10
#define UD0_PKT_EN	0x20

struct lt9611 {
	struct device *dev;
	struct drm_bridge bridge;
	struct drm_connector connector;

	struct regmap *regmap;

	struct device_node *dsi0_node;
	struct device_node *dsi1_node;
	struct mipi_dsi_device *dsi0;
	struct mipi_dsi_device *dsi1;

	bool ac_mode;

	struct gpio_desc *reset_gpio;
	struct gpio_desc *enable_gpio;
	struct gpio_desc *ocb_gpio;

	bool power_on;

	struct workqueue_struct *wq;
	struct work_struct hpd_work;

	struct regulator_bulk_data supplies[2];

	struct i2c_client *client;

	enum drm_connector_status status;

	u8 i2c_wbuf[WRITE_BUF_MAX_SIZE];
	u8 i2c_rbuf[READ_BUF_MAX_SIZE];
	u32 vic;
	struct mutex lock;
	bool hpd_status;
	bool fix_mode;
	struct drm_display_mode curr_mode;
	struct drm_display_mode debug_mode;
	u32 num_of_modes;
	struct list_head mode_list;
	/* EDID Funcs */
	u8 edid_buf[EDID_SEG_SIZE];
	struct edid *edid;
	struct workqueue_struct *edid_wq;
	struct work_struct edid_work;
	bool edid_with_ext_blk;
	bool hdmi_mode;
	/* LT9611 CEC support */
	struct cec_adapter *cec_adapter;
	u8 cec_log_addr;
	bool cec_en;
	bool cec_support;
	bool cec_hw_support;
	bool cec_status;
	struct cec_notifier *cec_notifier;
	struct workqueue_struct *cec_wq;
	struct work_struct cec_work;
	struct delayed_work cec_transmit_timeout_work;
};

static const struct regmap_config lt9611_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.cache_type = REGCACHE_NONE,
};

struct lt9611_mode {
	u16 hdisplay;
	u16 vdisplay;
	u8 fps;
	u8 lanes;
	u8 intfs;
};

struct lt9611_video_cfg {
	u32 h_front_porch;
	u32 h_pulse_width;
	u32 h_back_porch;
	u32 h_active;
	u32 v_front_porch;
	u32 v_pulse_width;
	u32 v_back_porch;
	u32 v_active;
	bool h_polarity;
	bool v_polarity;
	u32 vic;
	u32 pclk_khz;
};

static struct lt9611_mode lt9611_modes[] = {
	{ 3840, 2160, 30, 4, 1 }, /* 3840x2160 24bit 30Hz 4Lane 1ports */
	{ 1920, 1080, 60, 4, 1 }, /* 1080P 24bit 60Hz 4lane 1port */
	{ 1920, 1080, 30, 3, 1 }, /* 1080P 24bit 30Hz 3lane 1port */
	{ 1920, 1080, 24, 3, 1 },
	{ 720, 480, 60, 4, 1 },
	{ 720, 576, 50, 2, 1 },
	{ 640, 480, 60, 2, 1 },
};

typedef enum {
	VIDEO_640x480_60HZ = 0,
	VIDEO_720x480_60HZ = 1,
	VIDEO_1280x720_60HZ = 2,
	VIDEO_1920x1080_30HZ = 3,
	VIDEO_1920x1080_60HZ = 4,
	VIDEO_3840x1080_60HZ = 5,
	VIDEO_3840x2160_30HZ = 6,
} video_format_id;

enum lt9611_int_type {
	HPD_INTERRUPT_ENABLE,
	VID_CHG_INTERRUPT_ENABLE,
	CEC_INTERRUPT_ENABLE,
};

enum lt9611_aspect_ratio_type {
	RATIO_UNKOWN = 0,
	RATIO_4_3,
	RATIO_16_9,
	RATIO_16_10,
};

static struct lt9611_video_cfg video_tab[] = {
	{ 8,   96,  40,	640,  33, 2,  10, 480,	0, 0, 0,  25000	},//video_640x480_60Hz
	{ 16,  62,  60,	720,  9,  6,  30, 480,	0, 0, 0,  27000	},//video_720x480_60Hz
	{ 110, 40, 220, 1280, 5,  5,  20, 720,	1, 1, 0,  74250	},//video_1280x720_60Hz
	{ 88,  44, 148, 1920, 4,  5,  36, 1080, 1, 1, 0,  74250	},//video_1920x1080_30Hz
	{ 88,  44, 148, 1920, 4,  5,  36, 1080, 1, 1, 16, 148500 },//video_1920x1080_60Hz
	{ 176, 88, 296, 3840, 4,  5,  36, 1080, 1, 1, 0,  297000 },//video_3840x1080_60Hz
	{ 176, 88, 296, 3840, 8,  10, 72, 2160, 1, 1, 95,  297000 },//video_3840x2160_30Hz
};

video_format_id video_format = VIDEO_1920x1080_60HZ;
static bool hdmi_enable_output;
static unsigned int g_pcr_m;
static int lt9611_read_cec_msg(struct lt9611 *pdata, struct cec_msg *msg);
static int lt9611_cec_adap_init(struct lt9611 *pdata);
static void lt9611_cec_interrupt_handle(struct lt9611 *pdata);
// static void lt9611_HDP_Interrupt_Handle(struct lt9611 *lt9611);
static int lt9611_get_hpd_status(struct lt9611 *pdata);
static void lt9611_LowPower_mode(struct lt9611 *lt9611, bool on);
static void lt9611_on(struct lt9611 *lt9611, bool on);
static void lt9611_ctl_hdmi_output(struct lt9611 *pdata,bool enable);
static void lt9611_i2s_init(struct lt9611 *lt9611);
static int lt9611_enable_interrupts(struct lt9611 *pdata, enum lt9611_int_type type, bool on);
static void lt9611_read_ext_edid(struct lt9611 *pdata);

static int l9611_write(struct regmap *map, unsigned int reg, unsigned int val)
{
	int ret;

	//pr_err("[lt9611-register]%s: %d: reg= 0x%x, val= 0x%x\n", __func__, __LINE__, reg, val);

	ret = regmap_write(map, reg, val);
	if (ret) {
		pr_err("%s: %d: l9611_write failed, ret = %x\n", __func__, __LINE__, ret);
	}

	return ret;
}

static int lt9611_multi_reg_write(struct regmap *map, const struct reg_sequence *regs, int num_regs)
{
	int ret;
	//u8 i;

	//for (i=0; i < num_regs; i++) {
	//	pr_err("[lt9611-register]%s: %d: reg= 0x%x, val= 0x%x\n", __func__, __LINE__, regs[i].reg, regs[i].def);
	//}

	ret = regmap_multi_reg_write(map, regs, num_regs);
	if (ret) {
		pr_err("%s: %d: lt9611_multi_reg_write failed, ret = %d\n", __func__, __LINE__, ret);
	}

	return ret;
}

static int lt9611_read(struct regmap *map, unsigned int reg, unsigned int *val)
{
	int ret;

	ret = regmap_read(map, reg, val);

	//pr_err("[lt9611-register]%s: %d: reg= 0x%x, val= 0x%x\n", __func__, __LINE__, reg, *val);

	if (ret) {
		pr_err("%s: %d: lt9611_read failed, ret = %d\n", __func__, __LINE__, ret);
	}

	return ret;
}

static void lt9611_hpd_work(struct work_struct *work)
{
	char name[32], status[32];
	char *envp[5];
	char *event_string = "HOTPLUG=1";
	enum drm_connector_status last_status;
	struct drm_device *dev = NULL;
	struct lt9611 *pdata = container_of(work, struct lt9611, hpd_work);

	if (!pdata || !pdata->connector.funcs ||
		!pdata->connector.funcs->detect)
		return;

	dev = pdata->connector.dev;
	last_status = pdata->connector.status;
	pdata->connector.status =
		pdata->connector.funcs->detect(&pdata->connector, true);

	if (last_status == pdata->connector.status)
		return;

	scnprintf(name, 32, "name=%s",
		pdata->connector.name);
	scnprintf(status, 32, "status=%s",
		drm_get_connector_status_name(pdata->connector.status));
	pr_debug("[%s]:[%s]\n", name, status);
	envp[0] = name;
	envp[1] = status;
	envp[2] = event_string;
	envp[3] = NULL;
	envp[4] = NULL;
	kobject_uevent_env(&dev->primary->kdev->kobj, KOBJ_CHANGE, envp);
	if (dev->mode_config.funcs->output_poll_changed)
		dev->mode_config.funcs->output_poll_changed(dev);
	drm_client_dev_hotplug(dev);
}

static struct lt9611 *bridge_to_lt9611(struct drm_bridge *bridge)
{
	return container_of(bridge, struct lt9611, bridge);
}

static struct lt9611 *connector_to_lt9611(struct drm_connector *connector)
{
	return container_of(connector, struct lt9611, connector);
}

static int lt9611_mipi_input_analog(struct lt9611 *lt9611)
{
	struct reg_sequence reg_cfg[] = {
		{ 0xff, 0x81 },
		{ 0x06, 0x60 }, /*port A rx current*/
		{ 0x07, 0x3f }, //eq
		{ 0x08, 0x3f }, //eq
		{ 0x0a, 0xfe }, /*port A ldo voltage set*/
		{ 0x0b, 0xbf }, /*enable port A lprx*/
	
		{ 0x11, 0x60 }, /*port B rx current*/
		{ 0x12, 0x3f }, //eq
		{ 0x13, 0x3f }, //eq
		{ 0x15, 0xfe }, /*port B ldo voltage set*/
		{ 0x16, 0xbf }, /*enable port B lprx*/

		{ 0x1c, 0x03 }, /*PortA clk lane no-LP mode*/
		{ 0x20, 0x03 }, /*PortB clk lane with-LP mode*/
	};

	mutex_lock(&lt9611->lock);
	lt9611_multi_reg_write(lt9611->regmap, reg_cfg, ARRAY_SIZE(reg_cfg));
	mutex_unlock(&lt9611->lock);

	return 0;
}

static void lt9611_mipi_video_setup(struct lt9611 *lt9611)
{
	u32 h_total, h_act, hpw, hfp, hss;
	u32 v_total, v_act, vpw, vfp, vss;
	struct lt9611_video_cfg *cfg = &video_tab[video_format];
	struct drm_display_mode *mode = &lt9611->curr_mode;
	if (!mode) {
		h_total = cfg->h_active + cfg->h_front_porch + cfg->h_pulse_width + cfg->h_back_porch;
		v_total = cfg->v_active + cfg->v_front_porch + cfg->v_pulse_width + cfg->v_back_porch;

		h_act = cfg->h_active;
		hpw = cfg->h_pulse_width;
		hfp = cfg->h_front_porch;
		hss = cfg->h_pulse_width + cfg->h_back_porch;

		v_act = cfg->v_active;
		vpw = cfg->v_pulse_width;
		vfp = cfg->v_front_porch;
		vss = cfg->v_pulse_width + cfg->v_back_porch;
	} else { // parse curr_mode timing
		h_total = mode->htotal;
		v_total = mode->vtotal;

		h_act = mode->hdisplay;
		hpw = mode->hsync_end - mode->hsync_start;
		hfp = mode->hsync_start - mode->hdisplay;
		hss = mode->htotal - mode->hsync_start;

		v_act = mode->vdisplay;
		vpw = mode->vsync_end - mode->vsync_start;
		vfp = mode->vsync_start - mode->vdisplay;
		vss = mode->vtotal - mode->vsync_start;
	}

	l9611_write(lt9611->regmap, 0xff, 0x83);
	l9611_write(lt9611->regmap, 0x0d, (u8)(v_total / 256));
	l9611_write(lt9611->regmap, 0x0e, (u8)(v_total % 256));

	l9611_write(lt9611->regmap, 0x0f, (u8)(v_act / 256));
	l9611_write(lt9611->regmap, 0x10, (u8)(v_act % 256));

	l9611_write(lt9611->regmap, 0x11, (u8)(h_total / 256));
	l9611_write(lt9611->regmap, 0x12, (u8)(h_total % 256));

	l9611_write(lt9611->regmap, 0x13, (u8)(h_act / 256));
	l9611_write(lt9611->regmap, 0x14, (u8)(h_act % 256));

	l9611_write(lt9611->regmap, 0x15, (u8)(vpw % 256));
	l9611_write(lt9611->regmap, 0x16, (u8)(hpw % 256));

	l9611_write(lt9611->regmap, 0x17, (u8)(vfp % 256));
	l9611_write(lt9611->regmap, 0x18, (u8)(vss % 256));
	l9611_write(lt9611->regmap, 0x19, (u8)(hfp % 256));

	l9611_write(lt9611->regmap, 0x1a, (u8)(((hfp/256)<<4)+(hss/256)));
	l9611_write(lt9611->regmap, 0x1b, (u8)(hss % 256));

	pr_err("%s: %d: h_total=%d: v_total= %d: h_act= %d hpw = %d: hfp = %d : hss= %d: v_act=%d: vpw=%d: vfp=%d: vss=%d\n", 
		__func__, __LINE__, h_total, v_total, h_act, hpw, hfp, hss, v_act, vpw, vfp, vss);
}
#if 0
static int lt9611_pcr_setup(struct lt9611 *lt9611,
			    const struct drm_display_mode *mode)
{
	struct reg_sequence reg_cfg[] = {
		{ 0xff, 0x83 },
		{ 0x0b, 0x01 },
		{ 0x0c, 0x10 },
		{ 0x48, 0x00 },
		{ 0x49, 0x81 },

		/* stage 1 */
		{ 0x21, 0x4a },
		{ 0x24, 0x71 },
		{ 0x25, 0x30 },
		{ 0x2a, 0x01 },

		/* stage 2 */
		{ 0x4a, 0x40 },
		{ 0x1d, 0x10 },
	};

	lt9611_multi_reg_write(lt9611->regmap, reg_cfg, ARRAY_SIZE(reg_cfg));

#if 0
	switch (mode->hdisplay) {
	case 640:
		l9611_write(lt9611->regmap, 0x26, 0x14);
		break;
	case 1920:
		l9611_write(lt9611->regmap, 0x26, 0x37);
		break;
	case 3840:
		//l9611_write(lt9611->regmap, 0x0b, 0x03);
		//l9611_write(lt9611->regmap, 0x0c, 0xd0);
		//l9611_write(lt9611->regmap, 0x48, 0x03);
		//l9611_write(lt9611->regmap, 0x49, 0xe0);
		//l9611_write(lt9611->regmap, 0x24, 0x72);
		//l9611_write(lt9611->regmap, 0x25, 0x00);
		//l9611_write(lt9611->regmap, 0x2a, 0x01);
		//l9611_write(lt9611->regmap, 0x4a, 0x10);
		//l9611_write(lt9611->regmap, 0x1d, 0x10);
		//l9611_write(lt9611->regmap, 0x26, 0x37);
		break;
	}
#endif
	return 0;
}

u8 pcr_m_ex = 0x00;
static int lt9611_pll_setup(struct lt9611 *lt9611,
			    const struct drm_display_mode *mode)
{
	unsigned int pclk;
	u8 pcr_m;
	u8 i;
	u8 hdmi_post_div;
	struct lt9611_video_cfg *cfg = &video_tab[video_format];
	unsigned int pll_lock_flag ,cal_done_flag ,band_out;
	struct reg_sequence reg_cfg[] = {
		/* txpll init */
		{ 0xff, 0x81 },
		{ 0x23, 0x40 },
		{ 0x24, 0x62 },
		{ 0x25, 0x80 },
		{ 0x26, 0x55 },
		{ 0x2c, 0x37 },
		{ 0x2f, 0x01 },
		{ 0x27, 0x66 },
		{ 0x28, 0x88 },
		{ 0x2a, 0x20 },
	};

	lt9611_multi_reg_write(lt9611->regmap, reg_cfg, ARRAY_SIZE(reg_cfg));

	pclk = cfg->pclk_khz;

	if (pclk > 150000) {
		l9611_write(lt9611->regmap, 0x2d, 0x88);
		hdmi_post_div = 0x01;
	} else if (pclk > 70000){
		l9611_write(lt9611->regmap, 0x2d, 0x99);
		hdmi_post_div = 0x02;
	} else {
		l9611_write(lt9611->regmap, 0x2d, 0xaa);
		hdmi_post_div = 0x04;
	}

	pr_err("pclk = 0x%x\n", pclk);

	pcr_m = (u8)((pclk * 5 * hdmi_post_div) / 27000);
	pcr_m --;
	pcr_m_ex = pcr_m;
	pr_err("pcr_m = 0x%x, hdmi_post_div = %x\n", pcr_m, hdmi_post_div); //Hex

	l9611_write(lt9611->regmap, 0xff, 0x83);
	l9611_write(lt9611->regmap, 0x2d, 0x40); //M up limit
	l9611_write(lt9611->regmap, 0x31, 0x08); //M down limit
	l9611_write(lt9611->regmap, 0x26, 0x80 | pcr_m);

	pclk = pclk / 2;
	l9611_write(lt9611->regmap, 0xff, 0x82);
	l9611_write(lt9611->regmap, 0xe3, pclk / 65536); /* pclk[19:16] */

	pclk = pclk % 65536;
	l9611_write(lt9611->regmap, 0xe4, pclk / 256);  /* pclk[15:8]  */
	l9611_write(lt9611->regmap, 0xe5, pclk % 256);  /* pclk[7:0]   */

	l9611_write(lt9611->regmap, 0xde, 0x20);
	l9611_write(lt9611->regmap, 0xde, 0xe0);

	l9611_write(lt9611->regmap, 0xff, 0x80);
	l9611_write(lt9611->regmap, 0x11, 0x5a);
	l9611_write(lt9611->regmap, 0x11, 0xfa); /* Pcr clk reset */
	l9611_write(lt9611->regmap, 0x16, 0xf2);	
	l9611_write(lt9611->regmap, 0x18, 0xdc);
	l9611_write(lt9611->regmap, 0x18, 0xfc); /* pll analog reset */
	l9611_write(lt9611->regmap, 0x16, 0xf3);

	/* pll lock status */
	for (i = 0; i < 5; i++) {
		l9611_write(lt9611->regmap, 0x16, 0xe3); /* pll lock logic reset */
		l9611_write(lt9611->regmap, 0x16, 0xf3);

		l9611_write(lt9611->regmap, 0xff, 0x82);
		lt9611_read(lt9611->regmap, 0x15, &pll_lock_flag);
		lt9611_read(lt9611->regmap, 0xe6, &band_out);
		lt9611_read(lt9611->regmap, 0xe7, &cal_done_flag);

		if((pll_lock_flag & 0x80) && (cal_done_flag & 0x80) && (band_out != 0xff)) {
			pr_err("%s: %d : HDMI pll locked\n", __func__, __LINE__);
			break;
		} else {
			l9611_write(lt9611->regmap, 0xff, 0x80);
			l9611_write(lt9611->regmap, 0x11, 0x5a);
			msleep(10);
			l9611_write(lt9611->regmap, 0x11, 0xfa); /* Pcr clk reset */
			l9611_write(lt9611->regmap, 0x16, 0xf2); /* pll cal reset*/	
			l9611_write(lt9611->regmap, 0x18, 0xdc);
			msleep(10);
			l9611_write(lt9611->regmap, 0x18, 0xfc); /* pll analog reset */
			l9611_write(lt9611->regmap, 0x16, 0xf3);
			msleep(10);
			pr_err("%s: %d : HDMI pll unlocked, reset pll\n", __func__, __LINE__);
		}
	}

	return 0;
}
#endif
static int lt9611_video_check(struct lt9611 *lt9611)
{
	u32 v_total, v_act, h_act_a, h_act_b, h_total_sysclk;
	unsigned int temp;
	int ret;

	/* top module video check */
	l9611_write(lt9611->regmap, 0xff, 0x82);

	/* v_act */
	ret = lt9611_read(lt9611->regmap, 0x82, &temp);
	if (ret)
		goto end;

	v_act = temp << 8;
	ret = lt9611_read(lt9611->regmap, 0x83, &temp);
	if (ret)
		goto end;
	v_act = v_act + temp;

	/* v_total */
	ret = lt9611_read(lt9611->regmap, 0x6c, &temp);
	if (ret)
		goto end;
	v_total = temp << 8;
	ret = lt9611_read(lt9611->regmap, 0x6d, &temp);
	if (ret)
		goto end;
	v_total = v_total + temp;

	/* h_total_sysclk */
	ret = lt9611_read(lt9611->regmap, 0x86, &temp);
	if (ret)
		goto end;
	h_total_sysclk = temp << 8;
	ret = lt9611_read(lt9611->regmap, 0x87, &temp);
	if (ret)
		goto end;
	h_total_sysclk = h_total_sysclk + temp;

	/* h_act_a */
	l9611_write(lt9611->regmap, 0xff, 0x83);
	ret = lt9611_read(lt9611->regmap, 0x82, &temp);
	if (ret)
		goto end;
	h_act_a = temp << 8;
	ret = lt9611_read(lt9611->regmap, 0x83, &temp);
	if (ret)
		goto end;
	h_act_a = (h_act_a + temp)/3;

	/* h_act_b */
	l9611_write(lt9611->regmap, 0xff, 0x83);
	ret = lt9611_read(lt9611->regmap, 0x86, &temp);
	if (ret)
		goto end;
	h_act_b = temp << 8;
	ret = lt9611_read(lt9611->regmap, 0x87, &temp);
	if (ret)
		goto end;
	h_act_b = (h_act_b + temp)/3;

	dev_err(lt9611->dev, "video check: h_act_a=%d, h_act_b=%d, v_act=%d, v_total=%d, h_total_sysclk=%d\n",
		h_act_a, h_act_b, v_act, v_total, h_total_sysclk);

	return 0;

end:
	dev_err(lt9611->dev, "read video check error\n");
	return ret;
}
#if 0
static void lt9611_hdmi_tx_digital(struct lt9611 *lt9611)
{
	struct lt9611_video_cfg *cfg = &video_tab[video_format];
	u8 pb0,pb2,pb4;
	u8 VIC;

	VIC = cfg->vic;
	if (VIC == 95) {
		pb4 = 0x00;
	} else {
		pb4 =  VIC;
	}

	pb2 = 0x28; // (aspact_ratio << 4) + 0x08 , aspact_ratio : 0=no data, 1=4:3, 2=16:9, 3=no data
	pb0 = (((pb2 + pb4) <= 0x5f)?(0x5f - pb2 - pb4):(0x15f - pb2 - pb4));
	pr_err("pb0 = 0x%x, VIC = %x\n", pb0, VIC);

	l9611_write(lt9611->regmap, 0xff, 0x82);
	l9611_write(lt9611->regmap, 0xd6, 0x8e); //hdmi=0x8e,dvi=0x0e
	l9611_write(lt9611->regmap, 0xd7, 0x04);

	l9611_write(lt9611->regmap, 0xff, 0x84);
	l9611_write(lt9611->regmap, 0x43, pb0);
	l9611_write(lt9611->regmap, 0x45, pb2);
	l9611_write(lt9611->regmap, 0x47, pb4); // vic

	l9611_write(lt9611->regmap, 0xff, 0x84);
	l9611_write(lt9611->regmap, 0x10, 0x02); //data iland
	l9611_write(lt9611->regmap, 0x12, 0x64); //act_h_blank

	if (VIC == 95) {
		// VS_IF, 4k 30hz need send VS_IF packet
		l9611_write(lt9611->regmap, 0x3d, 0x2a); // infoFrame_en,AIF_PKT_EN|AVI_PKT_EN|UD0_PKT_EN
		l9611_write(lt9611->regmap, 0x74, 0x81); //HB0
		l9611_write(lt9611->regmap, 0x75, 0x01); //HB1
		l9611_write(lt9611->regmap, 0x76, 0x05); //HB2
		l9611_write(lt9611->regmap, 0x77, 0x49); //PB0
		l9611_write(lt9611->regmap, 0x78, 0x03); //PB1
		l9611_write(lt9611->regmap, 0x79, 0x0c); //PB2
		l9611_write(lt9611->regmap, 0x7a, 0x00); //PB3
		l9611_write(lt9611->regmap, 0x7b, 0x20); //PB4
		l9611_write(lt9611->regmap, 0x7c, 0x01); //PB5
	} else {
		l9611_write(lt9611->regmap, 0xff, 0x84);
		l9611_write(lt9611->regmap, 0x3d, 0x0a); // infoFrame_en,AIF_PKT_EN|AVI_PKT_EN
	}
}
#endif
static void lt9611_hdmi_tx_phy(struct lt9611 *lt9611)
{
	struct reg_sequence reg_cfg[] = {
		{ 0xff, 0x81 },
		{ 0x30, 0x6a },
		{ 0x31, 0x44 }, /* HDMI DC mode */
		{ 0x32, 0x4a },
		{ 0x33, 0x0b },
		{ 0x34, 0x00 },
		{ 0x35, 0x00 },
		{ 0x36, 0x00 },
		{ 0x37, 0x44 },
		{ 0x3f, 0x0f },
		{ 0x40, 0x98 },
		{ 0x41, 0x98 },
		{ 0x42, 0x98 },
		{ 0x43, 0x98 },
		{ 0x44, 0x0a },
	};

	/* HDMI AC mode */
	if (lt9611->ac_mode)
		reg_cfg[2].def = 0x73;

	lt9611_multi_reg_write(lt9611->regmap, reg_cfg, ARRAY_SIZE(reg_cfg));
}

static irqreturn_t lt9611_irq_thread_handler(int irq, void *dev_id)
{
	struct lt9611 *pdata = dev_id;
	unsigned int irq_flag0 = 0;
	unsigned int irq_flag1 = 0;
	unsigned int irq_flag2 = 0;
	unsigned int irq_flag3 = 0;
	unsigned int cec_msg_status = 0;
	int hpd_old_status = pdata->hpd_status;
	int hpd_triggerred, vid_changed, cec_triggerred;
// Read IRQ status
	mutex_lock(&pdata->lock);
	l9611_write(pdata->regmap, 0xff, 0x82);
	lt9611_read(pdata->regmap, 0x0c, &irq_flag0);
	lt9611_read(pdata->regmap, 0x0d, &irq_flag1);
	lt9611_read(pdata->regmap, 0x0e, &irq_flag2);
	lt9611_read(pdata->regmap, 0x0f, &irq_flag3);
	l9611_write(pdata->regmap, 0xff, 0x86);
	lt9611_read(pdata->regmap, 0xd2, &cec_msg_status);
	l9611_write(pdata->regmap, 0xfc, 0x7f);
	l9611_write(pdata->regmap, 0xfc, 0x00);//cec irq clr
	l9611_write(pdata->regmap, 0xff, 0x82);
	l9611_write(pdata->regmap, 0x05, 0xff);//clear3
	l9611_write(pdata->regmap, 0x05, 0x7f);//clear3
	l9611_write(pdata->regmap, 0x07, 0xff); //clear3
	l9611_write(pdata->regmap, 0x07, 0x3f); //clear3
	mutex_unlock(&pdata->lock);
	vid_changed = irq_flag0 & BIT(0);
	cec_triggerred = irq_flag1 & BIT(7);
	hpd_triggerred = irq_flag3 & (BIT(7)|BIT(6));
	pdata->cec_status = cec_msg_status;
	dev_err(pdata->dev, "flag0:0x%2x,flag1:0x%2x,flag2:0x%2x,flag3:0x%2x\n",
		irq_flag0, irq_flag1, irq_flag2, irq_flag3);
	if (hpd_triggerred) {
		if (lt9611_get_hpd_status(pdata) != hpd_old_status) {
			dev_dbg(pdata->dev,"Hpd changed\n");
			queue_work(pdata->wq, &pdata->hpd_work);
			if (!pdata->hpd_status && pdata->cec_hw_support) {
				/* Unconfigure existing cec physical address */
				cec_notifier_phys_addr_invalidate(pdata->cec_notifier);
				cec_queue_pin_hpd_event(pdata->cec_adapter, false, 0);
			} else if (pdata->hpd_status && pdata->cec_hw_support) {
				cec_queue_pin_hpd_event(pdata->cec_adapter, true, 0);
			}
			lt9611_LowPower_mode(pdata, 0);
			msleep(500);
			queue_work(pdata->edid_wq, &pdata->edid_work);
		}
	}
	if (cec_triggerred && pdata->cec_hw_support) {
		lt9611_cec_interrupt_handle(pdata);
		if (pdata->cec_status) {
			queue_work(pdata->cec_wq, &pdata->cec_work);
		}
	}
	return IRQ_HANDLED;
}

#if 0
static void lt9611_enable_hpd_interrupts(struct lt9611 *lt9611)
{
	unsigned int val;

	dev_err(lt9611->dev, "enabling hpd interrupts\n");

	l9611_write(lt9611->regmap, 0xff, 0x82);
	lt9611_read(lt9611->regmap, 0x03, &val);

	val &= ~0xc0;
	l9611_write(lt9611->regmap, 0x03, val);
	l9611_write(lt9611->regmap, 0x07, 0xff); //clear
	l9611_write(lt9611->regmap, 0x07, 0x3f);
}
#endif

static void lt9611_init_mipi_lane(struct lt9611 *pdata)
{
	unsigned int settle_cnt = 0;
	mutex_lock(&pdata->lock);
	l9611_write(pdata->regmap, 0xff, 0x82);
	l9611_write(pdata->regmap, 0x4f, 0x80); //[7] = Select ad_txpll_d_clk.

	l9611_write(pdata->regmap, 0xff, 0x82);
	l9611_write(pdata->regmap, 0x50, 0x14);
	l9611_write(pdata->regmap, 0xff, 0x83);
	l9611_write(pdata->regmap, 0x03, 0x40);
	lt9611_read(pdata->regmap, 0xA0, &settle_cnt);
	if (settle_cnt > 0x40) {
		settle_cnt = 0x06;
	} else {
		settle_cnt /= 2;
	}
	l9611_write(pdata->regmap, 0xff, 0x83);
	l9611_write(pdata->regmap, 0x00, 0x0); //PortA
	l9611_write(pdata->regmap, 0x04, 0x0); //PortB
	l9611_write(pdata->regmap, 0x02, settle_cnt); //PortA
	l9611_write(pdata->regmap, 0x06, settle_cnt); //PortB
	l9611_write(pdata->regmap, 0x0A, 0x00); //Single Port
	mutex_unlock(&pdata->lock);
}

static int lt9611_power_on(struct lt9611 *lt9611)
{
	int ret;
	const struct reg_sequence seq[] = {
		/* LT9611_System_Init */
		{ 0xFF, 0x81 },
		{ 0x01, 0x18 }, /* sel xtal clock */

		{ 0xff, 0x82 },
		{ 0x51, 0x11 },

		/* timer for frequency meter */
		{ 0xff, 0x82 },
		{ 0x1b, 0x69 }, /*timer 2*/
		{ 0x1c, 0x78 },
		{ 0xcb, 0x69 }, /*timer 1 */
		{ 0xcc, 0x78 },

		/* power consumption for work */
		{ 0xff, 0x80 },
		{ 0x04, 0xf0 },
		{ 0x06, 0xf0 },
		{ 0x0a, 0x80 },
		{ 0x0b, 0x46 },
		{ 0x0d, 0xef },
		{ 0x11, 0xfa },
	};

	if (lt9611->power_on)
		return 0;
	
	dev_err(lt9611->dev, "power on\n");

	ret = lt9611_multi_reg_write(lt9611->regmap, seq, ARRAY_SIZE(seq));
	if (!ret)
		lt9611->power_on = true;

	lt9611_mipi_input_analog(lt9611);
	lt9611_init_mipi_lane(lt9611);
	lt9611_i2s_init(lt9611);
	// HDCP init
	// CSC init (For csi phy only)
	lt9611_hdmi_tx_phy(lt9611); // HDMI tx phy init
	/* interrupts init */
	lt9611_enable_interrupts(lt9611, HPD_INTERRUPT_ENABLE, true);
	lt9611_enable_interrupts(lt9611, VID_CHG_INTERRUPT_ENABLE, false);
	lt9611_enable_interrupts(lt9611, CEC_INTERRUPT_ENABLE, true);
#ifdef LT9611_DEBUG
	LT9611_Frequency_Meter_Byte_Clk();
	LT9611_Dphy_debug();
	LT9611_Htotal_Sysclk();
#endif
	return ret;
}

#if 1
static int lt9611_power_off(struct lt9611 *lt9611)
{
	int ret;
	const struct reg_sequence off[] = {
		{ 0xff, 0x81 },
		{ 0x30, 0x00 },
	};

	dev_err(lt9611->dev, "power off\n");

	ret = lt9611_multi_reg_write(lt9611->regmap, off, ARRAY_SIZE(off));
	if (!ret)
		lt9611->power_on = false;

	return ret;
}
#endif

static void lt9611_i2s_init(struct lt9611 *lt9611)
{
	const struct reg_sequence init[] = {
		{ 0xff, 0x82 },
		{ 0xd6, 0x8c },
		{ 0xd7, 0x04 },

		{ 0xff, 0x84 },
		{ 0x06, 0x08 },
		{ 0x07, 0x10 },

		{ 0x34, 0xd4 },
	};

	lt9611_multi_reg_write(lt9611->regmap, init, ARRAY_SIZE(init));
}

static void lt9611_reset(struct lt9611 *lt9611)
{
	gpiod_set_value_cansleep(lt9611->reset_gpio, 1);
	msleep(20);
	gpiod_set_value_cansleep(lt9611->reset_gpio, 0);
	msleep(100);
	gpiod_set_value_cansleep(lt9611->reset_gpio, 1);
	msleep(100);
}

static void lt9611_assert_5v(struct lt9611 *lt9611)
{
	if (!lt9611->enable_gpio)
		return;

	gpiod_set_value_cansleep(lt9611->enable_gpio, 1);
	msleep(20);
	gpiod_set_value_cansleep(lt9611->ocb_gpio, 1);
	msleep(20);
}

static int lt9611_regulator_init(struct lt9611 *lt9611)
{
	int ret;

	lt9611->supplies[0].supply = "vdd";
	lt9611->supplies[1].supply = "vcc";
	ret = devm_regulator_bulk_get(lt9611->dev, 2, lt9611->supplies);
	if (ret < 0)
		return ret;

	return regulator_set_load(lt9611->supplies[0].consumer, 300000);
}

static int lt9611_regulator_enable(struct lt9611 *lt9611)
{
	int ret;

	ret = regulator_enable(lt9611->supplies[0].consumer);
	if (ret < 0)
		return ret;

	usleep_range(1000, 10000);

	ret = regulator_enable(lt9611->supplies[1].consumer);
	if (ret < 0) {
		regulator_disable(lt9611->supplies[0].consumer);
		return ret;
	}

	return 0;
}

static struct lt9611_mode *lt9611_find_mode(const struct drm_display_mode *mode)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(lt9611_modes); i++) {
		if (lt9611_modes[i].hdisplay == mode->hdisplay &&
		    lt9611_modes[i].vdisplay == mode->vdisplay &&
		    lt9611_modes[i].fps == drm_mode_vrefresh(mode)) {
			return &lt9611_modes[i];
		}
	}

	return NULL;
}

/* connector funcs */
static enum drm_connector_status
lt9611_connector_detect(struct drm_connector *connector, bool force)
{
	int hpd_status = 0;
	struct lt9611 *pdata = connector_to_lt9611(connector);

	if (force) {
		hpd_status = lt9611_get_hpd_status(pdata);
		if (hpd_status) {
			// read_edid
			lt9611_read_ext_edid(pdata);
		}
	}
	if (hdmi_enable_output)
		return connector_status_connected;

	return pdata->status;
}
static void lt9611_read_ext_edid(struct lt9611 *pdata)
{
	pr_err("Not Implement Yet\n");
			//   if(extended_flag < 2) //no block 2, stop reading edid. 
			// {
			// 	printf("\r\n no block 2, stop reading edid");
			// 	goto end; 
			// }
			// else
			// {
			// 	for(i=0;i< 8;i++) //  // block 2 & 3
			// 	{
			// 		HDMI_WriteI2C_Byte(0x05,i*32); //0x00 is EDID offset address
			// 		HDMI_WriteI2C_Byte(0x07,0x76); //0x31
			// 		HDMI_WriteI2C_Byte(0x07,0x74); //0x31
			// 		HDMI_WriteI2C_Byte(0x07,0x77); //0x37
			// 		Timer0_Delay1ms(5); // wait 5ms for reading edid data.
			// 		if(HDMI_ReadI2C_Byte(0x40)&0x02) //KEY_DDC_ACCS_DONE=1
			// 		{
			// 			if(HDMI_ReadI2C_Byte(0x40)&0x50)//DDC No Ack or Abitration lost
			// 			{
			// 			 printf("\r\nread edid failed: no ack");
			// 			 goto end;
			// 			}
			// 			else
			// 			{
			// 					printf("\r\n");
			// 				for(j=0; j<32; j++)
			// 					{
			// 						edid_data = HDMI_ReadI2C_Byte(0x83);
			// 						//Sink_EDID[256+i*32+j]= edid_data; // write edid data to Sink_EDID[];
			// 						printf("%02bx,",edid_data);
			// 					}
			// 				if(i == 3)
			// 				{
			// 					if(extended_flag < 3) //no block 3, stop reading edid. 
			// 					{
			// 						printf("\r\n no block 3, stop reading edid");
			// 						goto end; 
			// 					}
			// 				}
			// 			}
			// 		}
			// 		else
			// 		{
			// 			printf("\r\nread edid failed: accs not done");
			// 			goto end;
			// 		}
			// 	}
			// }
}

static int lt9611_read_edid(struct lt9611 *lt9611)
{
	unsigned int temp;
	int ret = 0;
	int i, j, extended_flag, extend_num;

	memset(lt9611->edid_buf, 0, EDID_SEG_SIZE);
	mutex_lock(&lt9611->lock);
	l9611_write(lt9611->regmap, 0xff, 0x85);
	l9611_write(lt9611->regmap, 0x03, 0xc9);
	l9611_write(lt9611->regmap, 0x04, 0xa0); /* 0xA0 is EDID device address */
	l9611_write(lt9611->regmap, 0x05, 0x00); /* 0x00 is EDID offset address */
	l9611_write(lt9611->regmap, 0x06, 0x20); /* length for read */
	l9611_write(lt9611->regmap, 0x14, 0x7f);

	for (i = 0 ; i < 8 ; i++) {// 2 blocks edid lengh 128 * 2 = 256
		l9611_write(lt9611->regmap, 0x05, i * 32); /* offset address */
		l9611_write(lt9611->regmap, 0x07, 0x36);
		l9611_write(lt9611->regmap, 0x07, 0x34); // pre 0x31
		l9611_write(lt9611->regmap, 0x07, 0x37);
		usleep_range(5000, 10000);

		lt9611_read(lt9611->regmap, 0x40, &temp);

		if (temp & 0x02) {  /*KEY_DDC_ACCS_DONE=1*/
			for (j = 0; j < 32; j++) {
				lt9611_read(lt9611->regmap, 0x83, &temp);
				lt9611->edid_buf[i*32+j] = temp;
				if ((i == 3) && (j == 30)) {
					extended_flag = temp & 0x03;
				}
			}
			if ((i == 3) && (extended_flag < 1)) {
				dev_info(lt9611->dev, "Only have 1 part edid block end\n");
				goto end;
			}
		} else if (temp & 0x50) { /* DDC No Ack or Abitration lost */
			dev_err(lt9611->dev, "read edid failed: no ack\n");
			ret = -EIO;
			goto end;
		} else {
			dev_err(lt9611->dev, "read edid failed: access not done\n");
			ret = -EIO;
			goto end;
		}
	}
	lt9611->cec_support = true;
	lt9611->edid_with_ext_blk = true;
	lt9611->hdmi_mode = true;
	extend_num = lt9611->edid_buf[0x7e];
	if (extend_num == 0){
		lt9611->cec_support = false;
		lt9611->edid_with_ext_blk = false;
		lt9611->hdmi_mode = false;
	}
	lt9611_read_ext_edid(lt9611);
	dev_err(lt9611->dev, "read edid succeeded, checksum = 0x%x\n",
		lt9611->edid_buf[255]);

end:
	l9611_write(lt9611->regmap, 0x03, 0xc2);
	l9611_write(lt9611->regmap, 0x07, 0x1f);
	mutex_unlock(&lt9611->lock);
	return ret;
}

/* TODO: add support for more extenstion blocks */
static int lt9611_get_edid_block(void *data, u8 *buf, unsigned int block,
				  size_t len)
{
	struct lt9611 *pdata = data;

	dev_err(pdata->dev, "get edid block: block=%d, len=%d\n", block, (int)len);
	if ((!pdata->edid_with_ext_blk) && (block != 0)) {
		pr_info("No extension block, maybe connector is DVI interface.\n");
		return 0;
	}
	memcpy(buf, pdata->edid_buf + block * 128, len);
	return 0;
}

void lt9611_helper_read_edid(struct lt9611 *pdata)
{
	struct cec_notifier *notify = pdata->cec_notifier;
#ifdef LT9611_DEBUG
	int num = 0;
#endif
	lt9611_read_edid(pdata);
	pdata->edid = drm_do_get_edid(&pdata->connector,
			lt9611_get_edid_block, pdata);
#ifdef LT9611_DEBUG
	for (num = 0; num < 2; num++) {
		print_hex_dump(KERN_WARNING,
			"" , DUMP_PREFIX_NONE, 16, 1,
			pdata->edid_buf + num * 128,
			EDID_LENGTH, false);
	}
	pr_err("pdata->edid=[%d]\n", (pdata->edid == NULL));
#endif
	// Get new CEC physical address after EDID changed.
	if (pdata->cec_support && pdata->cec_hw_support)
		cec_notifier_set_phys_addr_from_edid(notify, pdata->edid);
}

void lt9611_edid_work(struct work_struct *work)
{
	struct lt9611 *pdata = container_of(work, struct lt9611, edid_work);

	pr_info("Reading edid.\n");

	lt9611_helper_read_edid(pdata);
}
#define MODE_SIZE(m) ((m)->hdisplay * (m)->vdisplay)
#define MODE_REFRESH_DIFF(c, t) (abs((c) - (t)))
#define MODE_MAX_CLK  (297000)
#define MODE_MAX_PANEL_SIZE  (3840 * 2160)
static struct drm_display_mode * get_best_mode(struct drm_connector *connector)
{
	struct drm_display_mode *t, *cur_mode, *preferred_mode = NULL;
	int cur_vrefresh, preferred_vrefresh;
	int target_refresh = 60;
	int target_min_refresh = 25;

	if (list_empty(&connector->probed_modes))
		return preferred_mode;

	preferred_mode = list_first_entry(&connector->probed_modes,
					struct drm_display_mode, head);
	list_for_each_entry_safe(cur_mode, t, &connector->probed_modes, head) {
        if (MODE_SIZE(cur_mode) == MODE_MAX_PANEL_SIZE 
            && cur_mode->vrefresh >= target_refresh)
			continue;

		cur_mode->type &= ~DRM_MODE_TYPE_PREFERRED;
		if(cur_mode->clock > MODE_MAX_CLK )
			continue;
		if(MODE_SIZE(cur_mode) > MODE_MAX_PANEL_SIZE )
			continue;
		if (cur_mode == preferred_mode)
			continue;
		cur_vrefresh = cur_mode->vrefresh ?
			cur_mode->vrefresh : drm_mode_vrefresh(cur_mode);
		if(cur_vrefresh < target_min_refresh)
			continue;
		/*Largest mode is preferred*/
		if (MODE_SIZE(cur_mode) > MODE_SIZE(preferred_mode))
			preferred_mode = cur_mode;

		preferred_vrefresh = preferred_mode->vrefresh ?
			preferred_mode->vrefresh :
			drm_mode_vrefresh(preferred_mode);

		/*At a given size, try to get closest to target refresh*/
		if(MODE_SIZE(cur_mode) == MODE_SIZE(preferred_mode)) {
			if ((MODE_REFRESH_DIFF(cur_vrefresh, target_refresh) <= MODE_REFRESH_DIFF(preferred_vrefresh, target_refresh) &&
			(cur_vrefresh <= target_refresh) && (preferred_vrefresh <= target_refresh)))
			{
				preferred_mode = cur_mode;
			}
			if ((MODE_REFRESH_DIFF(cur_vrefresh, target_refresh) >= MODE_REFRESH_DIFF(preferred_vrefresh, target_refresh) &&
			(cur_vrefresh >= target_refresh) && (preferred_vrefresh >= target_refresh)))
			{
				preferred_mode = cur_mode;
			}
		}
	}

	return preferred_mode;
}

static void lt9611_choose_best_mode(struct drm_connector *connector)
{
	struct drm_display_mode *preferred_mode;
	preferred_mode = get_best_mode(connector);
	if (preferred_mode) {
		pr_err("Prefered mode is %s fps=[%d]\n", preferred_mode->name,preferred_mode->vrefresh);
		preferred_mode->type |= DRM_MODE_TYPE_PREFERRED;
	}
}
static void lt9611_set_preferred_mode(struct drm_connector *connector)
{
	struct lt9611 *pdata = connector_to_lt9611(connector);
	struct drm_display_mode *mode, *last_mode;
	const char *string;
	// FIRST, check manual set mode
	if (pdata->fix_mode) {
		list_for_each_entry(mode, &connector->probed_modes, head) {
			mode->type &= ~DRM_MODE_TYPE_PREFERRED;
			if (pdata->debug_mode.vdisplay == mode->vdisplay &&
				pdata->debug_mode.hdisplay == mode->hdisplay &&
				pdata->debug_mode.vrefresh == mode->vrefresh) {
				mode->type |= DRM_MODE_TYPE_PREFERRED;
			}
		}
	// if not check edid is vaild?
	} else if (pdata->edid) {
		lt9611_choose_best_mode(connector);
	// if edid is invaild, check connector is connected
	} else if (!of_property_read_string(pdata->dev->of_node,
			"lt,preferred-mode", &string)) {
		list_for_each_entry(mode,
			&connector->probed_modes, head) {
			mode->type &= ~DRM_MODE_TYPE_PREFERRED;
			if (!strcmp(mode->name, string))
				mode->type |=
					DRM_MODE_TYPE_PREFERRED;
		}
	} else {
		list_for_each_entry(mode,
			&connector->probed_modes, head) {
			mode->type &= ~DRM_MODE_TYPE_PREFERRED;
			last_mode = mode;
		}
		last_mode->type |= DRM_MODE_TYPE_PREFERRED;
	}
}
static int lt9611_connector_get_modes(struct drm_connector *connector)
{
#if 0
	struct lt9611 *lt9611 = connector_to_lt9611(connector);
	unsigned int count;
	struct edid *edid;

	dev_err(lt9611->dev, "get modes\n");

	lt9611_power_on(lt9611);
	edid = drm_do_get_edid(connector, lt9611_get_edid_block, lt9611);
	drm_connector_update_edid_property(connector, edid);
	count = drm_add_edid_modes(connector, edid);
	if (lt9611->cec_support && lt9611->cec_hw_support) {
		cec_notifier_set_phys_addr_from_edid(
				lt9611->cec_notifier, lt9611->edid);
	}
	kfree(edid);

	return count;
#else
	struct lt9611 *lt9611 = connector_to_lt9611(connector);
	struct drm_display_mode *mode, *m;
	unsigned int count = 0;

	dev_err(lt9611->dev, "get modes\n");
	list_for_each_entry(mode, &lt9611->mode_list, head) {
		m = drm_mode_duplicate(connector->dev, mode);
		if (!m) {
			pr_err("failed to add hdmi mode %dx%d\n",
				mode->hdisplay, mode->vdisplay);
			break;
		}
		drm_mode_probed_add(connector, m);
	}
	count = lt9611->num_of_modes;
	lt9611_set_preferred_mode(connector);
	return count;
#endif
}

static enum drm_mode_status lt9611_connector_mode_valid(
	struct drm_connector *connector, struct drm_display_mode *mode)
{
	struct lt9611_mode *lt9611_mode = lt9611_find_mode(mode);

	return lt9611_mode ? MODE_OK : MODE_BAD;
}

/* bridge funcs */
static void lt9611_bridge_enable(struct drm_bridge *bridge)
{
#if 1
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);
	dev_err(lt9611->dev, "bridge enable\n");

	msleep(500);

	lt9611_video_check(lt9611);
	lt9611_ctl_hdmi_output(lt9611, true);
#else
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);

	dev_err(lt9611->dev, "bridge enable\n");
#endif
}

static void lt9611_bridge_disable(struct drm_bridge *bridge)
{
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);
	lt9611_on(lt9611, false);
}

static struct drm_connector_helper_funcs lt9611_bridge_connector_helper_funcs = {
	.get_modes = lt9611_connector_get_modes,
	.mode_valid = lt9611_connector_mode_valid,
};

static const struct drm_connector_funcs lt9611_bridge_connector_funcs = {
	.fill_modes = drm_helper_probe_single_connector_modes,
	.detect = lt9611_connector_detect,
	.destroy = drm_connector_cleanup,
	.reset = drm_atomic_helper_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static struct mipi_dsi_device *lt9611_attach_dsi(struct lt9611 *lt9611,
						 struct device_node *dsi_node)
{
	const struct mipi_dsi_device_info info = { "lt9611", 0, NULL };
	struct mipi_dsi_device *dsi;
	struct mipi_dsi_host *host;
	int ret;

	host = of_find_mipi_dsi_host_by_node(dsi_node);
	if (!host) {
		dev_err(lt9611->dev, "failed to find dsi host\n");
		return ERR_PTR(-EPROBE_DEFER);
	}

	dsi = mipi_dsi_device_register_full(host, &info);
	if (IS_ERR(dsi)) {
		dev_err(lt9611->dev, "failed to create dsi device\n");
		return dsi;
	}

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
			  MIPI_DSI_MODE_VIDEO_HSE;

	ret = mipi_dsi_attach(dsi);
	if (ret < 0) {
		dev_err(lt9611->dev, "failed to attach dsi to host\n");
		mipi_dsi_device_unregister(dsi);
		return ERR_PTR(ret);
	}

	return dsi;
}

static int lt9611_bridge_attach(struct drm_bridge *bridge)
{
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);
	int ret;

	dev_err(lt9611->dev, "bridge attach\n");

	ret = drm_connector_init(bridge->dev, &lt9611->connector,
				 &lt9611_bridge_connector_funcs,
				 DRM_MODE_CONNECTOR_HDMIA);
	if (ret) {
		DRM_ERROR("Failed to initialize connector with drm\n");
		return ret;
	}

	drm_connector_helper_add(&lt9611->connector,
				 &lt9611_bridge_connector_helper_funcs);
	drm_connector_attach_encoder(&lt9611->connector, bridge->encoder);

	if (!bridge->encoder) {
		DRM_ERROR("Parent encoder object not found");
		return -ENODEV;
	}

	/* Attach primary DSI */
	lt9611->dsi0 = lt9611_attach_dsi(lt9611, lt9611->dsi0_node);
	if (IS_ERR(lt9611->dsi0))
		return PTR_ERR(lt9611->dsi0);

	/* Attach secondary DSI, if specified */
	if (lt9611->dsi1_node) {
		lt9611->dsi1 = lt9611_attach_dsi(lt9611, lt9611->dsi1_node);
		if (IS_ERR(lt9611->dsi1)) {
			ret = PTR_ERR(lt9611->dsi1);
			goto err_unregister_dsi0;
		}
	}

	return 0;

err_unregister_dsi0:
	mipi_dsi_device_unregister(lt9611->dsi0);

	return ret;
}

static void lt9611_bridge_detach(struct drm_bridge *bridge)
{
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);

	if (lt9611->dsi1) {
		mipi_dsi_detach(lt9611->dsi1);
		mipi_dsi_device_unregister(lt9611->dsi1);
	}

	mipi_dsi_detach(lt9611->dsi0);
	mipi_dsi_device_unregister(lt9611->dsi0);
}

static enum drm_mode_status
lt9611_bridge_mode_valid(struct drm_bridge *bridge,
			 const struct drm_display_mode *mode)
{
	struct lt9611_mode *lt9611_mode = lt9611_find_mode(mode);
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);

	if (lt9611_mode->intfs > 1 && !lt9611->dsi1) {
		return MODE_PANEL;
	} else {
		return MODE_OK;
	}
}

static void lt9611_bridge_pre_enable(struct drm_bridge *bridge)
{

	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);

	dev_err(lt9611->dev, "bridge pre_enable\n");
	lt9611_on(lt9611, true);
#if 0
	l9611_write(lt9611->regmap, 0xff, 0x80);
	l9611_write(lt9611->regmap, 0xee, 0x01);
#endif
}

static void lt9611_bridge_post_disable(struct drm_bridge *bridge)
{
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);

	dev_err(lt9611->dev, "bridge post_disable\n");

	/* TODO: We still need to figure out how to best put the
	 * hardware to sleep while still allowing hotplug
	 * detection to work here. -jstultz
	 */
}

static void lt9611_bridge_mode_set(struct drm_bridge *bridge,
				   const struct drm_display_mode *mode,
				   const struct drm_display_mode *adj_mode)
{
#if 0
	struct lt9611 *lt9611 = bridge_to_lt9611(bridge);
	struct hdmi_avi_infoframe avi_frame;
	int ret;

	dev_err(lt9611->dev, "bridge mode_set: hdisplay=%d, vdisplay=%d, vrefresh=%d, clock=%d\n",
		adj_mode->hdisplay, adj_mode->vdisplay,
		adj_mode->vrefresh, adj_mode->clock);

	lt9611_mipi_input_digital(lt9611, mode);
	lt9611_pll_setup(lt9611, mode);
	lt9611_mipi_video_setup(lt9611, mode);
	lt9611_pcr_setup(lt9611, mode);

	ret = drm_hdmi_avi_infoframe_from_display_mode(&avi_frame,
						       &lt9611->connector,
						       mode);
	if (!ret) {
		lt9611->vic = avi_frame.video_code;
	}
#else
	struct lt9611 *pdata = bridge_to_lt9611(bridge);

	dev_err(pdata->dev, "bridge mode_set: hdisplay=%d, vdisplay=%d, vrefresh=%d, clock=%d\n",
		adj_mode->hdisplay, adj_mode->vdisplay,
		adj_mode->vrefresh, adj_mode->clock);
	drm_mode_copy(&pdata->curr_mode, adj_mode);
	if (adj_mode->hdisplay == 3840 && adj_mode->vdisplay == 2160 && adj_mode->vrefresh == 30) {
		video_format = VIDEO_3840x2160_30HZ;
	} else {
		video_format = VIDEO_1920x1080_60HZ;
	}
#endif
}

static const struct drm_bridge_funcs lt9611_bridge_funcs = {
	.attach = lt9611_bridge_attach,
	.detach = lt9611_bridge_detach,
	.mode_valid = lt9611_bridge_mode_valid,
	.pre_enable   = lt9611_bridge_pre_enable,
	.enable = lt9611_bridge_enable,
	.disable = lt9611_bridge_disable,
	.post_disable = lt9611_bridge_post_disable,
	.mode_set = lt9611_bridge_mode_set,
};

static void lt9611_parse_dt_modes(struct device_node *np,
					struct list_head *head,
					u32 *num_of_modes)
{
	int rc = 0;
	struct drm_display_mode *mode;
	u32 mode_count = 0;
	struct device_node *node = NULL;
	struct device_node *root_node = NULL;
	u32 h_front_porch, h_pulse_width, h_back_porch;
	u32 v_front_porch, v_pulse_width, v_back_porch;
	bool h_active_high, v_active_high;
	u32 flags = 0;

	root_node = of_get_child_by_name(np, "lt,customize-modes");
	if (!root_node) {
		root_node = of_parse_phandle(np, "lt,customize-modes", 0);
		if (!root_node) {
			pr_info("No entry present for lt,customize-modes\n");
			return;
		}
	}

	for_each_child_of_node(root_node, node) {
		rc = 0;
		mode = kzalloc(sizeof(*mode), GFP_KERNEL);
		if (!mode) {
			pr_err("Out of memory\n");
			rc =  -ENOMEM;
			continue;
		}

		rc = of_property_read_u32(node, "lt,mode-h-active",
						&mode->hdisplay);
		if (rc) {
			pr_err("failed to read h-active, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-h-front-porch",
						&h_front_porch);
		if (rc) {
			pr_err("failed to read h-front-porch, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-h-pulse-width",
						&h_pulse_width);
		if (rc) {
			pr_err("failed to read h-pulse-width, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-h-back-porch",
						&h_back_porch);
		if (rc) {
			pr_err("failed to read h-back-porch, rc=%d\n", rc);
			goto fail;
		}

		h_active_high = of_property_read_bool(node,
						"lt,mode-h-active-high");

		rc = of_property_read_u32(node, "lt,mode-v-active",
						&mode->vdisplay);
		if (rc) {
			pr_err("failed to read v-active, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-v-front-porch",
						&v_front_porch);
		if (rc) {
			pr_err("failed to read v-front-porch, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-v-pulse-width",
						&v_pulse_width);
		if (rc) {
			pr_err("failed to read v-pulse-width, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-v-back-porch",
						&v_back_porch);
		if (rc) {
			pr_err("failed to read v-back-porch, rc=%d\n", rc);
			goto fail;
		}

		v_active_high = of_property_read_bool(node,
						"lt,mode-v-active-high");

		rc = of_property_read_u32(node, "lt,mode-refresh-rate",
						&mode->vrefresh);
		if (rc) {
			pr_err("failed to read refresh-rate, rc=%d\n", rc);
			goto fail;
		}

		rc = of_property_read_u32(node, "lt,mode-clock-in-khz",
						&mode->clock);
		if (rc) {
			pr_err("failed to read clock, rc=%d\n", rc);
			goto fail;
		}

		mode->hsync_start = mode->hdisplay + h_front_porch;
		mode->hsync_end = mode->hsync_start + h_pulse_width;
		mode->htotal = mode->hsync_end + h_back_porch;
		mode->vsync_start = mode->vdisplay + v_front_porch;
		mode->vsync_end = mode->vsync_start + v_pulse_width;
		mode->vtotal = mode->vsync_end + v_back_porch;
		if (h_active_high)
			flags |= DRM_MODE_FLAG_PHSYNC;
		else
			flags |= DRM_MODE_FLAG_NHSYNC;
		if (v_active_high)
			flags |= DRM_MODE_FLAG_PVSYNC;
		else
			flags |= DRM_MODE_FLAG_NVSYNC;
		mode->flags = flags;

		if (!rc) {
			mode_count++;
			list_add_tail(&mode->head, head);
		}

		drm_mode_set_name(mode);
fail:
		if (rc) {
			kfree(mode);
			continue;
		}
	}

	if (num_of_modes)
		*num_of_modes = mode_count;
}

static int lt9611_parse_dt(struct device *dev,
	struct lt9611 *lt9611)
{
	lt9611->dsi0_node = of_graph_get_remote_node(dev->of_node, 0, -1);
	if (!lt9611->dsi0_node) {
		DRM_DEV_ERROR(dev,
			"failed to get remote node for primary dsi\n");
		return -ENODEV;
	}

	lt9611->dsi1_node = of_graph_get_remote_node(dev->of_node, 1, -1);
	lt9611->cec_hw_support = of_property_read_bool(dev->of_node, "lt,cec-support");
	lt9611->ac_mode = of_property_read_bool(dev->of_node, "lt,ac-mode");
	INIT_LIST_HEAD(&lt9611->mode_list);
	lt9611_parse_dt_modes(dev->of_node,
			&lt9611->mode_list, &lt9611->num_of_modes);
	dev_err(lt9611->dev, "ac_mode=%d hw_cec_support=%d\n", lt9611->ac_mode, lt9611->cec_hw_support);

	return 0;
}

static int lt9611_gpio_init(struct lt9611 *lt9611)
{
	struct device *dev = lt9611->dev;

	lt9611->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(lt9611->reset_gpio)) {
		dev_err(dev, "failed to acquire reset gpio\n");
		return PTR_ERR(lt9611->reset_gpio);
	}

	lt9611->enable_gpio = devm_gpiod_get_optional(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(lt9611->enable_gpio)) {
		dev_err(dev, "failed to acquire enable gpio\n");
		return PTR_ERR(lt9611->enable_gpio);
	}

	lt9611->ocb_gpio = devm_gpiod_get_optional(dev, "ocb",
						      GPIOD_OUT_LOW);
	if (IS_ERR(lt9611->ocb_gpio)) {
		dev_err(dev, "failed to acquire ocb gpio\n");
		return PTR_ERR(lt9611->ocb_gpio);
	}

	return 0;
}

static int lt9611_read_device_rev(struct lt9611 *lt9611)
{
	unsigned int rev, chip_id0, chip_id1;
	int ret;

	l9611_write(lt9611->regmap, 0xff, 0x80);
	l9611_write(lt9611->regmap, 0xee, 0x01);

	ret = lt9611_read(lt9611->regmap, 0x02, &rev);
	if (ret)
		dev_err(lt9611->dev, "failed to read revision: %d\n", ret);

	dev_err(lt9611->dev, "LT9611 revsion: 0x%x\n", rev);

	ret = lt9611_read(lt9611->regmap, 0x00, &chip_id0);
	ret = lt9611_read(lt9611->regmap, 0x01, &chip_id1);
	if (ret)
		dev_err(lt9611->dev, "failed to read revision: %d\n", ret);
	else
		dev_err(lt9611->dev, "LT9611 chip: 0x%x, 0x%x\n", chip_id0, chip_id1);

	return ret;
}

static void lt9611_LowPower_mode(struct lt9611 *lt9611, bool on)
{
	/* only hpd irq is working for low power consumption */
	/* 1.8V: 15 mA */
	if (on) {
		pr_err("%s: %d : Enter low power mode", __func__, __LINE__);
		l9611_write(lt9611->regmap, 0xff, 0x81);
		l9611_write(lt9611->regmap, 0x02, 0x49);
		l9611_write(lt9611->regmap, 0x23, 0x80);
		//0x00 --> 0xc0, tx phy and clk can not power down, otherwise dc det don't work
		l9611_write(lt9611->regmap, 0x30, 0x00);

		l9611_write(lt9611->regmap, 0xff, 0x80);
		l9611_write(lt9611->regmap, 0x11, 0x0a);
	} else {
		pr_err("%s: %d : Exit low power mode", __func__, __LINE__);
		l9611_write(lt9611->regmap, 0xff, 0x81);
		l9611_write(lt9611->regmap, 0x02, 0x12);
		l9611_write(lt9611->regmap, 0x23, 0x40);
		l9611_write(lt9611->regmap, 0x30, 0xea);

		l9611_write(lt9611->regmap, 0xff, 0x80);
		l9611_write(lt9611->regmap, 0x11, 0xfa);
	}
}

static void lt9611_ctl_hdmi_output(struct lt9611 *pdata, bool enable)
{
	if (enable) {
		/* Enable HDMI output */
		l9611_write(pdata->regmap, 0xff, 0x81);
		l9611_write(pdata->regmap, 0x23, 0x40);
		l9611_write(pdata->regmap, 0xff, 0x82);
		l9611_write(pdata->regmap, 0xde, 0x20);
		l9611_write(pdata->regmap, 0xff, 0x80);
		l9611_write(pdata->regmap, 0x18, 0xdc); /* txpll sw rst */
		l9611_write(pdata->regmap, 0x18, 0xfc);
		l9611_write(pdata->regmap, 0x16, 0xf1); /* txpll calibration rest */ 
		l9611_write(pdata->regmap, 0x16, 0xf3);
		l9611_write(pdata->regmap, 0x11, 0x5a); //Pcr reset
		l9611_write(pdata->regmap, 0x11, 0xfa);
		l9611_write(pdata->regmap, 0xff, 0x81);
		l9611_write(pdata->regmap, 0x30, 0xea);
	} else {
		/* Disable HDMI output */
		l9611_write(pdata->regmap, 0xff, 0x81);
		l9611_write(pdata->regmap, 0x30, 0x00);
		l9611_write(pdata->regmap, 0x23, 0x80);
	}
	// HDCP Func TBD
	// if(lt9611.hdcp_encryption == hdcp_enable) {
	// 	LT9611_HDCP_Enable();
	// } else {
	// 	LT9611_HDCP_Disable();
	// }
}

static int lt9611_get_hpd_status(struct lt9611 *pdata)
{
	unsigned int detect = 0;
	l9611_write(pdata->regmap, 0xff, 0x82);
	lt9611_read(pdata->regmap, 0x5e, &detect);
	if (detect & BIT(2)) {
		pdata->hpd_status = 1;
		pdata->status = connector_status_connected;
	} else {
		pdata->hpd_status = 0;
		pdata->status = connector_status_disconnected;
	}

	return pdata->hpd_status;
}

static void lt9611_cec_interrupt_handle(struct lt9611 *pdata)
{
	u8 cec_msg_status = 0;
	if (pdata->cec_hw_support) {
		cec_msg_status = pdata->cec_status;
		if (cec_msg_status & BIT(0)) {
			cec_transmit_attempt_done(pdata->cec_adapter, CEC_TX_STATUS_OK);
			dev_dbg(pdata->dev, "CEC_TX_STATUS_OK\n");
		} else if (cec_msg_status & BIT(2)) {
			cec_transmit_attempt_done(pdata->cec_adapter,
						CEC_TX_STATUS_NACK);
			dev_dbg(pdata->dev, "CEC_TX_STATUS_NACK\n");
		}
		if (pdata->hpd_status)
			cec_queue_pin_hpd_event(pdata->cec_adapter, true, 0);
		else {
			cec_notifier_phys_addr_invalidate(pdata->cec_notifier);
			cec_queue_pin_hpd_event(pdata->cec_adapter, false, 0);
		}
		// If cec interrupted and cec ready,
		// then call cec workqueue to process cec message.
		if (pdata->cec_status)
			queue_work(pdata->cec_wq, &pdata->cec_work);
	} else {
		dev_info(pdata->dev, "HDMI CEC not support yet, ignore\n");
	}
}

void LT9611_PLL(struct lt9611 *pdata)
{
    u32 pclk;
    unsigned int pll_lock_flag, cal_done_flag, band_out;
    unsigned int hdmi_post_div;
    u8 i;
    pclk = pdata->curr_mode.clock;
    dev_info(pdata->dev, "LT9611_PLL: set rx pll = %u\n", pclk);
    l9611_write(pdata->regmap, 0xff, 0x81);
    l9611_write(pdata->regmap, 0x23, 0x40);
    l9611_write(pdata->regmap, 0x24, 0x62);
    l9611_write(pdata->regmap, 0x25, 0x80);
    l9611_write(pdata->regmap, 0x26, 0x55);
    l9611_write(pdata->regmap, 0x2c, 0x37);
    l9611_write(pdata->regmap, 0x2f, 0x01);
    l9611_write(pdata->regmap, 0x27, 0x66);
    l9611_write(pdata->regmap, 0x28, 0x88);
    l9611_write(pdata->regmap, 0x2a, 0x20);
    if (pclk > 150000) {
        l9611_write(pdata->regmap, 0x2d, 0x88);
        hdmi_post_div = 0x01;
    } else if (pclk > 80000) {
        l9611_write(pdata->regmap, 0x2d, 0x99);
        hdmi_post_div = 0x02;
    } else {
        l9611_write(pdata->regmap, 0x2d, 0xaa);
        hdmi_post_div = 0x04;
    }
    g_pcr_m = (u8)((pclk * 5 * hdmi_post_div) / 27000);
    g_pcr_m--;
    dev_info(pdata->dev, "LT9611_PLL: g_pcr_m = 0x%x, hdmi_post_div = %d\n", g_pcr_m, hdmi_post_div);
    l9611_write(pdata->regmap, 0xff, 0x83);
    l9611_write(pdata->regmap, 0x2d, 0x40);
    l9611_write(pdata->regmap, 0x31, 0x08);
    l9611_write(pdata->regmap, 0x26, 0x80 | g_pcr_m);
    pclk = pclk / 2;
    l9611_write(pdata->regmap, 0xff, 0x82);
    l9611_write(pdata->regmap, 0xe3, pclk / 65536);
    pclk = pclk % 65536;
    l9611_write(pdata->regmap, 0xe4, pclk / 256);
    l9611_write(pdata->regmap, 0xe5, pclk % 256);
    l9611_write(pdata->regmap, 0xde, 0x20);
    l9611_write(pdata->regmap, 0xde, 0xe0);
    l9611_write(pdata->regmap, 0xff, 0x80);
    l9611_write(pdata->regmap, 0x11, 0x5a);
    l9611_write(pdata->regmap, 0x11, 0xfa);
    l9611_write(pdata->regmap, 0x16, 0xf2);
    l9611_write(pdata->regmap, 0x18, 0xdc);
    l9611_write(pdata->regmap, 0x18, 0xfc);
    l9611_write(pdata->regmap, 0x16, 0xf3);
    // pll lock status
    for (i = 0; i < 6; i++) {
        l9611_write(pdata->regmap, 0xff, 0x80);
        l9611_write(pdata->regmap, 0x16, 0xe3);
        l9611_write(pdata->regmap, 0x16, 0xf3);
        l9611_write(pdata->regmap, 0xff, 0x82);
        lt9611_read(pdata->regmap, 0xe7, &cal_done_flag);
        lt9611_read(pdata->regmap, 0xe6, &band_out);
        lt9611_read(pdata->regmap, 0x15, &pll_lock_flag);
        if ((pll_lock_flag & 0x80) && (cal_done_flag & 0x80) && (band_out != 0xff)) {
            dev_info(pdata->dev, "LT9611_PLL: HDMI pll locked, band out: 0x%x\n", band_out);
            break;
        } else {
            l9611_write(pdata->regmap, 0xff, 0x80);
            l9611_write(pdata->regmap, 0x11, 0x5a);
            l9611_write(pdata->regmap, 0x11, 0xfa);
            l9611_write(pdata->regmap, 0x16, 0xf2);
            l9611_write(pdata->regmap, 0x18, 0xdc);
            l9611_write(pdata->regmap, 0x18, 0xfc);
            l9611_write(pdata->regmap, 0x16, 0xf3);
            dev_warn(pdata->dev, "LT9611_PLL: HDMI pll unlocked, reset pll\n");
        }
    }
}
void LT9611_MIPI_Pcr(struct lt9611 *pdata)
{
	u8 POL;
	u16 hact;
	struct drm_display_mode *mode = &pdata->curr_mode;
	unsigned int settle_cnt;
	hact = mode->hdisplay;
	POL = ((mode->flags & DRM_MODE_FLAG_PHSYNC) ? 0x02 : 0x00) |
			((mode->flags & DRM_MODE_FLAG_PVSYNC) ? 0x01 : 0x00);
	POL = ~POL;
	POL &= 0x03;
	l9611_write(pdata->regmap, 0xff, 0x83);
	lt9611_read(pdata->regmap, 0xA0, &settle_cnt);
	dev_err(pdata->dev,"Settle_cnt(Before) = 0x%2x\n", settle_cnt);
	if (settle_cnt > 0x40) {
		settle_cnt = 0x06;
	} else {
		settle_cnt /= 2;
	}
	dev_err(pdata->dev,"Settle_cnt(After) = 0x%2x\n", settle_cnt);
	l9611_write(pdata->regmap, 0x02, settle_cnt);
	l9611_write(pdata->regmap, 0x06, settle_cnt);
	l9611_write(pdata->regmap, 0x0b, 0x01); // vsync read delay(reference value)
	l9611_write(pdata->regmap, 0x0c, 0x10);
	l9611_write(pdata->regmap, 0x48, 0x00); // de mode delay
	l9611_write(pdata->regmap, 0x49, 0x81); // =1/4 hact
	// stage 1
	l9611_write(pdata->regmap, 0x21, 0x4a); // bit[3:0] step[11:8]
	l9611_write(pdata->regmap, 0x24, 0x71); // bit[7:4]v/h/de mode; line for clk stb[11:8]
	l9611_write(pdata->regmap, 0x25, 0x30); // line for clk stb[7:0]
	l9611_write(pdata->regmap, 0x2a, 0x01); // clk stable in
	// stage 2
	l9611_write(pdata->regmap, 0x4a, 0x40); // offset //0x10
	l9611_write(pdata->regmap, 0x1d, (0x10 | POL)); // PCR de mode step setting.
	lt9611_mipi_video_setup(pdata);
	l9611_write(pdata->regmap, 0xff, 0x83);
	l9611_write(pdata->regmap, 0x26, g_pcr_m);
	l9611_write(pdata->regmap, 0xff, 0x80);
	l9611_write(pdata->regmap, 0x11, 0x5a); // Pcr reset
	l9611_write(pdata->regmap, 0x11, 0xfa);
}
static unsigned int gcd(unsigned int a, unsigned int b)
{
    while (b != 0) {
        unsigned int t = b;
        b = a % b;
        a = t;
    }
    return a;
}

static enum lt9611_aspect_ratio_type calculate_aspect_ratio(const struct drm_display_mode *mode)
{
    unsigned int width = mode->hdisplay;
    unsigned int height = mode->vdisplay;
    unsigned int divisor, aspect_width, aspect_height;
    divisor = gcd(width, height);
    aspect_width = width / divisor;
    aspect_height = height / divisor;
		
    printk(KERN_INFO "Aspect Ratio: %u:%u\n", aspect_width, aspect_height);

	if (aspect_width == 4 && aspect_height == 3) {
		return RATIO_4_3;
	} else if (aspect_width == 16 && aspect_height == 9) {
		return RATIO_16_9;
	} else {
		return RATIO_UNKOWN;
	}
}
void LT9611_HDMI_TX_Digital(struct lt9611 *pdata)
{
	u8 vic = drm_match_cea_mode(&pdata->curr_mode);
	u8 aspect_ratio = calculate_aspect_ratio(&pdata->curr_mode);
	u8 pb0, pb2, pb4;
	u8 infoFrame_en;
	infoFrame_en = (AIF_PKT_EN | AVI_PKT_EN | SPD_PKT_EN);
	dev_info(pdata->dev, "%s: infoFrame_en = 0x%02x\n", __func__, infoFrame_en);
	pb2 = (aspect_ratio << 4) + 0x08;
	pb4 = vic;
	pb0 = ((pb2 + pb4) <= 0x5f) ? (0x5f - pb2 - pb4) : (0x15f - pb2 - pb4);
	l9611_write(pdata->regmap, 0xff, 0x82);
	if (pdata->hdmi_mode) {
		l9611_write(pdata->regmap, 0xd6, 0x8e); // sync polarity
		dev_info(pdata->dev, "%s: HDMI mode = HDMI\n",__func__);
	} else {
		l9611_write(pdata->regmap, 0xd6, 0x0e); // sync polarity
		dev_info(pdata->dev, "%s: HDMI mode = DVI\n",__func__);
	}
	// USE i2s
	l9611_write(pdata->regmap, 0xd7, 0x04);
	// AVI
	l9611_write(pdata->regmap, 0xff, 0x84);
	l9611_write(pdata->regmap, 0x43, pb0);   // AVI_PB0
	l9611_write(pdata->regmap, 0x45, pb2);  // AVI_PB2
	l9611_write(pdata->regmap, 0x47, pb4);  // AVI_PB4
	l9611_write(pdata->regmap, 0xff, 0x84);
	l9611_write(pdata->regmap, 0x10, 0x02); // data island
	l9611_write(pdata->regmap, 0x12, 0x64); // act_h_blank
	// VS_IF, 4k 30hz need send VS_IF packet.
	if (vic == 95) {
		l9611_write(pdata->regmap, 0xff, 0x84);
		l9611_write(pdata->regmap, 0x3d, infoFrame_en | UD0_PKT_EN); // UD1 infoframe enable
		l9611_write(pdata->regmap, 0x74, 0x81);  // HB0
		l9611_write(pdata->regmap, 0x75, 0x01);  // HB1
		l9611_write(pdata->regmap, 0x76, 0x05);  // HB2
		l9611_write(pdata->regmap, 0x77, 0x49);  // PB0
		l9611_write(pdata->regmap, 0x78, 0x03);  // PB1
		l9611_write(pdata->regmap, 0x79, 0x0c);  // PB2
		l9611_write(pdata->regmap, 0x7a, 0x00);  // PB3
		l9611_write(pdata->regmap, 0x7b, 0x20);  // PB4
		l9611_write(pdata->regmap, 0x7c, 0x01);  // PB5
	} else {
		l9611_write(pdata->regmap, 0xff, 0x84);
		l9611_write(pdata->regmap, 0x3d, infoFrame_en); // UD1 infoframe enable
	}
	if (infoFrame_en & SPD_PKT_EN) {
		l9611_write(pdata->regmap, 0xff, 0x84);
		l9611_write(pdata->regmap, 0xc0, 0x00);  // HB0
		l9611_write(pdata->regmap, 0xc1, 0x00);  // HB1
		l9611_write(pdata->regmap, 0xc2, 0x00);  // HB2
		l9611_write(pdata->regmap, 0xc3, 0x00);  // PB0
		l9611_write(pdata->regmap, 0xc4, 0x00);  // PB1
		l9611_write(pdata->regmap, 0xc5, 0x00);  // PB2
		l9611_write(pdata->regmap, 0xc6, 0x00);  // PB3
		l9611_write(pdata->regmap, 0xc7, 0x00);  // PB4
		l9611_write(pdata->regmap, 0xc8, 0x00);  // PB5
	}
}

static void lt9611_on(struct lt9611 *lt9611, bool on)
{
	if (on) {
		LT9611_PLL(lt9611);
		LT9611_MIPI_Pcr(lt9611);
		LT9611_HDMI_TX_Digital(lt9611);
	} else {
		lt9611_ctl_hdmi_output(lt9611, on);
	}
}

static ssize_t detect_info_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct lt9611 *pdata = dev_get_drvdata(dev);
	return snprintf(buf, 4, "%d\n", pdata->hpd_status);
}

static ssize_t send_cec_msg_store(struct device *dev,
		struct device_attribute *attr, const char *buf,
		size_t count)
{
	int i, value;
	u8 len = (u8) strlen(buf);
	__u8 msg[CEC_MAX_MSG_SIZE];
	size_t j;
	char hex[3];
	struct lt9611 *pdata = dev_get_drvdata(dev);

	if (!pdata) {
		pr_err("lt9611 pdata is NULL\n");
		return -EINVAL;
	}

	memset(msg, 0, CEC_MAX_MSG_SIZE);

	len = (len > CEC_MAX_MSG_SIZE) ? 16 : len;

	for (j = 0; j < len/2; j++) {
        strncpy(hex, buf + j*2, 2);
        hex[2] = '\0';

		sscanf(hex, "%x", &value);
		msg[j] = (__u8)value;
    }

	mutex_lock(&pdata->lock);
	l9611_write(pdata->regmap, 0xff, 0x86);
	l9611_write(pdata->regmap, 0xf5, 0x01); // Lock rx data buff
	l9611_write(pdata->regmap, 0xf4, len);

	for (i = 0; i < len; i++)
		l9611_write(pdata->regmap, 0xe4 + i, msg[i]);

	l9611_write(pdata->regmap, 0xf9, 0x03); // Start send message
	mdelay(25 * i); // Wait for HDMI device
    l9611_write(pdata->regmap, 0xf5, 0x00); //unlock rx data buff
	l9611_write(pdata->regmap, 0xf9, 0x02);
	mutex_unlock(&pdata->lock);

	/* To check what message sent from Android HAL. */
	for (i = 0; i < len/2; i++)
		pr_alert("transmitting msg[%d] = %x\n", i, msg[i]);
	return count;
}

static ssize_t get_hpd_stat_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct lt9611 *pdata = dev_get_drvdata(dev);

	return scnprintf(buf, 2, "%d\n", (pdata->hpd_status)?1:0);
}

static ssize_t enable_hdmi_output_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct lt9611 *pdata = dev_get_drvdata(dev);
	if (!pdata) {
		pr_err("pdata is NULL\n");
		return -EINVAL;
	}
	return 0;
}

static ssize_t enable_hdmi_output_store(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf,
				  size_t count)
{
	struct lt9611 *pdata = dev_get_drvdata(dev);
	int ret;
	bool val;

	if (!pdata) {
		pr_err("pdata is NULL\n");
		return -EINVAL;
	}

	ret = kstrtobool(buf, &val);
	if (ret) {
		pr_err("Parse buf failed keep previous val\n");
		return count;
	}
	hdmi_enable_output = val;
	if (hdmi_enable_output) {
		pr_info("Self adaption is off , Keep current resolution\n");
		queue_work(pdata->wq, &pdata->hpd_work);
	}

	return count;
}

static ssize_t edid_buf_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	u8 *buffer;
	int num = 0, valid_extensions = 0;
	const u8 *ptr;
	int len = 0;
	int i;

	struct lt9611 *pdata = dev_get_drvdata(dev);
	if (!pdata) {
		pr_err("pdata is NULL\n");
		return -EINVAL;
	}

	if (pdata->status != connector_status_connected) {
		for (i = 0; i < 256; i++) {
			len += sprintf(buf+len, "00");
			if (((i + 1) % 16) == 0) {
				len += sprintf(buf+len, "\n");
			} else {
				len += sprintf(buf+len, " ");
			}
		}
		return len;
	}

	buffer = pdata->edid_buf;
	if (buffer[1] != 0xFF) {
		// read edid manually
		lt9611_read_edid(pdata);
	}

	valid_extensions = buffer[0x7e];

	for (num = 0; num < 2; num++) {
		if (num == 1 && valid_extensions == 0) {
			break;
		}

		ptr = pdata->edid_buf + num * 128;
		for (i = 0; i < EDID_LENGTH; i++) {
			len += sprintf(buf+len, "%02x", ptr[i]);
			if (((i + 1) % 16) == 0) {
				len += sprintf(buf+len, "\n");
			} else {
				len += sprintf(buf+len, " ");
			}
		}
	}

	return len;
}

static DEVICE_ATTR_RO(detect_info);
static DEVICE_ATTR_WO(send_cec_msg);
static DEVICE_ATTR_RO(get_hpd_stat);
static DEVICE_ATTR_RW(enable_hdmi_output);
static DEVICE_ATTR_RO(edid_buf);

static struct attribute *lt9611_sysfs_attrs[] = {
	&dev_attr_detect_info.attr,
	&dev_attr_send_cec_msg.attr,
	&dev_attr_get_hpd_stat.attr,
	&dev_attr_enable_hdmi_output.attr,
	&dev_attr_edid_buf.attr,
	NULL,
};

static struct attribute_group lt9611_sysfs_attr_grp = {
	.attrs = lt9611_sysfs_attrs,
};

void lt9611_cec_logical_reset(struct lt9611 *pdata)
{
	l9611_write(pdata->regmap, 0xff, 0x80);
	l9611_write(pdata->regmap, 0x15, 0xf1);
	l9611_write(pdata->regmap, 0x15, 0xf9);
}

static int lt9611_cec_enable(struct cec_adapter *adap, bool enable)
{
	struct lt9611 *pdata = cec_get_drvdata(adap);

	pdata->cec_en = enable;

	if (!enable)
		lt9611_cec_logical_reset(pdata);

	return 0;
}

static int lt9611_cec_log_addr(struct cec_adapter *adap, u8 logical_addr)
{
	struct lt9611 *pdata = cec_get_drvdata(adap);

	pdata->cec_log_addr = logical_addr & 0xF;
	if (pdata->cec_log_addr != CEC_LOG_ADDR_INVALID) {
		mutex_lock(&pdata->lock);
		l9611_write(pdata->regmap, 0xff, 0x86);
		switch(pdata->cec_log_addr) {
			case 0:
				l9611_write(pdata->regmap, 0xf7, 0x01);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;
			case 1:
				l9611_write(pdata->regmap, 0xf7, 0x02);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 2:
				l9611_write(pdata->regmap, 0xf7, 0x03);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 3:
				l9611_write(pdata->regmap, 0xf7, 0x04);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 4:
				l9611_write(pdata->regmap, 0xf7, 0x10);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 5:
				l9611_write(pdata->regmap, 0xf7, 0x20);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 6:
				l9611_write(pdata->regmap, 0xf7, 0x30);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 7:
				l9611_write(pdata->regmap, 0xf7, 0x40);
				l9611_write(pdata->regmap, 0xf8, 0x00);
				break;

			case 8:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x01);
				break;

			case 9:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x02);
				break;

			case 10:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x03);
				break;

			case 11:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x04);
				break;

			case 12:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x10);
				break;

			case 13:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x20);
				break;

			case 14:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x30);
				break;

			case 15:
				l9611_write(pdata->regmap, 0xf7, 0x00);
				l9611_write(pdata->regmap, 0xf8, 0x40);
				break;

			default:
				break;
		}
		mutex_unlock(&pdata->lock);
	}
	return 0;
}

static int lt9611_cec_transmit(struct cec_adapter *adap, u8 attempts,
		u32 signal_free_time, struct cec_msg *msg)
{
	int i;
	struct lt9611 *pdata = cec_get_drvdata(adap);
	u32 len = (msg->len > CEC_MAX_MSG_SIZE) ? 16 : msg->len;

	mutex_lock(&pdata->lock);
	l9611_write(pdata->regmap, 0xff, 0x86);
	l9611_write(pdata->regmap, 0xf5, 0x01); // Lock rx data buff
	l9611_write(pdata->regmap, 0xf4, len);

	for (i = 0; i < len; i++)
		l9611_write(pdata->regmap, 0xe4 + i, msg->msg[i]);
	l9611_write(pdata->regmap, 0xf9, 0x03); // Start send message
	mdelay(25 * i); // Wait for HDMI device
    l9611_write(pdata->regmap, 0xf5, 0x00); //unlock rx data buff
	l9611_write(pdata->regmap, 0xf9, 0x02);
	mutex_unlock(&pdata->lock);

	/* To check what message sent from Android HAL. */
	for (i = 0; i < len; i++)
		pr_alert("transmitting msg[%d] = %x\n", i, msg->msg[i]);

	return 0;
}

struct cec_adap_ops lt9611_cec_ops = {
	.adap_enable = lt9611_cec_enable,
	.adap_log_addr = lt9611_cec_log_addr,
	.adap_transmit = lt9611_cec_transmit,
};

static int lt9611_cec_adap_init(struct lt9611 *pdata)
{
	int ret = 0;
	struct cec_adapter *adap = NULL;
	unsigned int cec_flags = CEC_CAP_DEFAULTS;

	if (!pdata) {
		pr_err("invalid input\n");
		return -EINVAL;
	}
	adap = cec_allocate_adapter(&lt9611_cec_ops, pdata,
			"lt9611_cec", cec_flags, 1);
	if (!adap) {
		pr_err("cec adapter allocate failed\n");
		return -ENOMEM;
	}

	pdata->cec_notifier = cec_notifier_get(pdata->dev);
	if (!pdata->cec_notifier) {
		pr_err("Get CEC notifier failed!\n");
		cec_delete_adapter(adap);
		pdata->cec_adapter = NULL;
		pdata->cec_support = false;
		pdata->cec_en = false;
		return -ENOMEM;
	}

	ret = cec_register_adapter(adap, pdata->dev);
	if (ret != 0) {
		pr_err("Can't register cec adapter, cec function won't support.\n");
		cec_delete_adapter(adap);
		pdata->cec_adapter = NULL;
		pdata->cec_support = false;
		pdata->cec_en = false;
	} else {
		pr_info("CEC adapter registered successfully.\n");
		pdata->cec_en = true;
		pdata->cec_support = true;
		pdata->cec_log_addr = CEC_LOG_ADDR_PLAYBACK_1;

		pdata->cec_adapter = adap;
		cec_register_cec_notifier(pdata->cec_adapter,
					pdata->cec_notifier);
	}
	return ret;
}

int lt9611_read_cec_msg(struct lt9611 *pdata, struct cec_msg *msg)
{
	unsigned int cec_len, i;
	int ret = 0;
	struct i2c_client *client = pdata->client;
	struct i2c_msg i2c_msg[CEC_MAX_MSG_SIZE * 2];

	mutex_lock(&pdata->lock);
	l9611_write(pdata->regmap, 0xff, 0x86);
	l9611_write(pdata->regmap, 0xf5, 0x01); // Lock rx data buff
	lt9611_read(pdata->regmap, 0xd3, &cec_len);
	if (cec_len > CEC_MAX_MSG_SIZE) {
		pr_err("ERROR: CEC message length = %u, will limit to %d\n",
				cec_len, CEC_MAX_MSG_SIZE);
		cec_len = CEC_MAX_MSG_SIZE;
	}
	if (cec_len == 0) {
		pr_err("ERROR: CEC message length = %u, skip read CEC message.\n",
				cec_len);
		ret = -EINVAL;
		goto end;
	}
	msg->len = cec_len;

	for (i = 0; i < msg->len; i++) {
		pdata->i2c_wbuf[i] = 0xd4 + i;
		i2c_msg[i * 2].addr = client->addr;
		i2c_msg[i * 2].flags = 0;
		i2c_msg[i * 2].len = 1;
		i2c_msg[i * 2].buf = &(pdata->i2c_wbuf[i]);
		i2c_msg[i * 2 + 1].addr = client->addr;
		i2c_msg[i * 2 + 1].flags = I2C_M_RD;
		i2c_msg[i * 2 + 1].len = 1;
		i2c_msg[i * 2 + 1].buf = &(msg->msg[i]);
	}

	if (i2c_transfer(client->adapter, i2c_msg, msg->len*2) != msg->len*2) {
		pr_err("i2c read failed\n");
		ret = -EIO;
		goto end;
	}
end:
	mutex_unlock(&pdata->lock);

	/* To check what message received from HDMI Sink */
	for (i = 0; i < msg->len; i++)
		pr_alert("received msg[%d] = %x", i, msg->msg[i]);
	return ret;
}

void lt9611_cec_work(struct work_struct *work)
{
	struct cec_msg cec_msg = {};
	struct lt9611 *pdata = container_of(work, struct lt9611, cec_work);

	if (!pdata->cec_status) {
		pr_info("CEC message is receiving.\n");
		return;
	}
	if (lt9611_read_cec_msg(pdata, &cec_msg) == 0)
		cec_received_msg(pdata->cec_adapter, &cec_msg);
}

static int lt9611_enable_interrupts(struct lt9611 *pdata, enum lt9611_int_type type, bool on)
{
	switch (type) {
		case HPD_INTERRUPT_ENABLE:
			if (on) {
				l9611_write(pdata->regmap, 0xff, 0x82);
				l9611_write(pdata->regmap, 0x07, 0xff); //clear3
				l9611_write(pdata->regmap, 0x07, 0x3f); //clear3
				l9611_write(pdata->regmap, 0x03, 0x3f); //mask3  //Tx_det
			} else {
				l9611_write(pdata->regmap, 0xff, 0x82);
				l9611_write(pdata->regmap, 0x07, 0xff); //clear3
				l9611_write(pdata->regmap, 0x03, 0xff); //mask3  //Tx_det
			}
			break;
		case VID_CHG_INTERRUPT_ENABLE:
			if (on) {
				l9611_write(pdata->regmap, 0xff, 0x82); 
				l9611_write(pdata->regmap, 0x9e, 0xff); //clear vid chk irq
				l9611_write(pdata->regmap, 0x9e, 0xf7); 
				l9611_write(pdata->regmap, 0x04, 0xff); //clear0
				l9611_write(pdata->regmap, 0x04, 0xfe); //clear0
				l9611_write(pdata->regmap, 0x00, 0xfe); //mask0 vid_chk_IRQ
			} else {
				l9611_write(pdata->regmap, 0xff, 0x82);
				l9611_write(pdata->regmap, 0x04, 0xff); //clear0
				l9611_write(pdata->regmap, 0x00, 0xff); //mask0  //vid_chk_IRQ
			}
			break;
		case CEC_INTERRUPT_ENABLE:
			if (on) {
				l9611_write(pdata->regmap, 0xff, 0x86);
				l9611_write(pdata->regmap, 0xfa, 0x00); //cec interrup mask
				l9611_write(pdata->regmap, 0xfc, 0x7f); //cec irq clr
				l9611_write(pdata->regmap, 0xfc, 0x00);
				/* cec irq init */
				l9611_write(pdata->regmap, 0xff, 0x82);
				l9611_write(pdata->regmap, 0x01, 0x7f); //mask bit[7]
				l9611_write(pdata->regmap, 0x05, 0xff); //clr bit[7]
				l9611_write(pdata->regmap, 0x05, 0x7f);
			} else {
				l9611_write(pdata->regmap, 0xff, 0x86);
				l9611_write(pdata->regmap, 0xfa, 0xff); //cec interrup mask
				l9611_write(pdata->regmap, 0xfc, 0x7f); //cec irq clr
				/* cec irq init */
				l9611_write(pdata->regmap, 0xff, 0x82);
				l9611_write(pdata->regmap, 0x01, 0xff); //mask bit[7]
				l9611_write(pdata->regmap, 0x05, 0xff); //clr bit[7]
			}
			break;
	}
	return 0;
}

static int lt9611_probe(struct i2c_client *client,
	 const struct i2c_device_id *id)
{
	struct lt9611 *lt9611;
	struct device *dev = &client->dev;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C)) {
		dev_err(dev, "device doesn't support I2C\n");
		return -ENODEV;
	}

	lt9611 = devm_kzalloc(dev, sizeof(*lt9611), GFP_KERNEL);
	if (!lt9611)
		return -ENOMEM;

	lt9611->dev = &client->dev;
	lt9611->client = client;
	hdmi_enable_output = true;
	lt9611->regmap = devm_regmap_init_i2c(client, &lt9611_regmap_config);
	if (IS_ERR(lt9611->regmap)) {
		DRM_ERROR("regmap i2c init failed\n");
		return PTR_ERR(lt9611->regmap);
	}

	ret = lt9611_parse_dt(&client->dev, lt9611);
	if (ret) {
		dev_err(dev, "failed to parse device tree\n");
		return ret;
	}

	ret = lt9611_gpio_init(lt9611);
	if (ret < 0)
		return ret;

	ret = lt9611_regulator_init(lt9611);
	if (ret < 0)
		return ret;

	lt9611_assert_5v(lt9611);

	ret = lt9611_regulator_enable(lt9611);
	if (ret)
		return ret;

	lt9611_reset(lt9611);
	mutex_init(&lt9611->lock);
	ret = lt9611_read_device_rev(lt9611);
	if (ret) {
		dev_err(dev, "failed to read chip rev\n");
		goto err_disable_regulators;
	}
	if (lt9611->cec_hw_support) {
		// AmTran LT9611 CEC support,
		ret = lt9611_cec_adap_init(lt9611);
		pr_info("LT9611 works, no need to upgrade FW\n");
		if (ret != 0) {
			lt9611->cec_hw_support = false;
			pr_err("LT9611 CEC initialize failed.\n");
		} else {
			pr_info("LT9611 CEC initialize success.\n");
		}
	}
	ret = devm_request_threaded_irq(dev, client->irq, NULL,
					lt9611_irq_thread_handler,
					IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING | IRQF_ONESHOT, "lt9611", lt9611);
	if (ret) {
		dev_err(dev, "failed to request irq\n");
		goto err_disable_regulators;
	}

	i2c_set_clientdata(client, lt9611);

	lt9611->bridge.funcs = &lt9611_bridge_funcs;
	lt9611->bridge.of_node = client->dev.of_node;

	drm_bridge_add(&lt9611->bridge);

	lt9611->wq = create_singlethread_workqueue("lt9611_wk");
	if (!lt9611->wq) {
		pr_err("Error creating lt9611 wq\n");
		goto err_disable_regulators;
	}
	INIT_WORK(&lt9611->hpd_work, lt9611_hpd_work);

	INIT_WORK(&lt9611->edid_work, lt9611_edid_work);

	lt9611->edid_wq = create_singlethread_workqueue("lt9611_edid_wk");
	if (!lt9611->edid_wq) {
		pr_err("Error creating lt9611 wq\n");
		//goto err_i2c_prog;
	}
	if (lt9611->cec_hw_support) {
		lt9611->cec_wq = create_singlethread_workqueue("lt9611_cec_workqueue");
		if (!lt9611->cec_wq) {
			pr_err("Error creating lt9611 cec workqueue\n");
		}
		INIT_WORK(&lt9611->cec_work, lt9611_cec_work);
	}
	lt9611_power_on(lt9611);
	ret = sysfs_create_group(&dev->kobj, &lt9611_sysfs_attr_grp);
	if (ret)
		pr_err("%s: sysfs group creation failed %d\n", __func__, ret);

	msleep(2000);

	return 0;

err_disable_regulators:
	regulator_bulk_disable(ARRAY_SIZE(lt9611->supplies), lt9611->supplies);

	of_node_put(lt9611->dsi0_node);
	of_node_put(lt9611->dsi1_node);

	return ret;
}

static int lt9611_remove(struct i2c_client *client)
{
	struct lt9611 *lt9611 = i2c_get_clientdata(client);
	struct device *dev = &client->dev;

	lt9611_enable_interrupts(lt9611, HPD_INTERRUPT_ENABLE, false);
	lt9611_enable_interrupts(lt9611, VID_CHG_INTERRUPT_ENABLE, false);
	lt9611_enable_interrupts(lt9611, CEC_INTERRUPT_ENABLE, false);
	lt9611_power_off(lt9611);
	sysfs_remove_group(&dev->kobj, &lt9611_sysfs_attr_grp);

	disable_irq(client->irq);

	drm_bridge_remove(&lt9611->bridge);

	regulator_bulk_disable(ARRAY_SIZE(lt9611->supplies), lt9611->supplies);

	of_node_put(lt9611->dsi0_node);
	of_node_put(lt9611->dsi1_node);

	if (lt9611->wq)
		destroy_workqueue(lt9611->wq);
	if (lt9611->cec_hw_support) {
		if (lt9611->cec_wq)
			destroy_workqueue(lt9611->cec_wq);
		if (lt9611->cec_adapter)
			cec_unregister_adapter(lt9611->cec_adapter);
		if (lt9611->cec_notifier)
			cec_notifier_put(lt9611->cec_notifier);
	}
	return 0;
}


static struct i2c_device_id lt9611_id[] = {
	{ "lt,lt9611", 0},
	{}
};

static const struct of_device_id lt9611_match_table[] = {
	{.compatible = "lt,lt9611"},
	{}
};
MODULE_DEVICE_TABLE(of, lt9611_match_table);

static struct i2c_driver lt9611_driver = {
	.driver = {
		.name = "lt9611",
		.of_match_table = lt9611_match_table,
	},
	.probe = lt9611_probe,
	.remove = lt9611_remove,
	.id_table = lt9611_id,
};
module_i2c_driver(lt9611_driver);

MODULE_LICENSE("GPL v2");

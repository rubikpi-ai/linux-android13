#ifndef LT9611_CEC_H
#define LT9611_CEC_H
#include <linux/types.h>

#define  CEC_ON
#define  JUDGE_BOARD_NAME_GPIO 60
struct lt9611_cec_msg {
        u8 cec_status;
        u8 rx_data_buff[16 + 1];
        u8 tx_data_buff[18];
        u8 logical_address;
        u16 physical_address;
        u8 destintion;
        u8 retries_times;
        bool la_allocation_done;
        bool report_physical_address_done;
};
typedef enum {
	CS_800 = 0x38,
	CS_500 = 0x35
}cs_board_name;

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

#define CEC_SEND_DONE	0x01
#define CEC_REC_DATA	0x02
#define CEC_NACK	    0x04
#define CEC_ARB_LOST	0x08
#define CEC_ERROR_INITIATOR	0x10
#define CEC_ERROR_FOLLOWER	0x20
#define CEC_WAKE_UP 	0x40

#define  MSG_MENU_LANGUAGE_SET   0x32
#define  MSG_STANDBY             0x36
#define  MSG_USRCNTRL_PRESS      0x44
#define  MSG_USRCNTRL_RELEASE    0x45
#define  MSG_OSD_GET             0x46
#define  MSG_OSD_SET             0x47
#define  MSG_PHYADDR_GET         0x83
#define  MSG_ROUTING_CHANGE      0x80
#define  MSG_PHYADDR_SET         0x84
#define  MSG_REQ_ACTIVE_SOURCE   0x85
#define  MSG_STREAM_SET          0x86
#define  MSG_VENDOR_CMD          0x89
#define  MSG_ACTIVESOURCE_GET    0x82
#define  MSG_VENDOR_GET          0x8C
#define  MSG_MENUSTATUS_GET      0x8D
#define  MSG_MENUSTATUS_SET      0x8E
#define  MSG_MEBUSTATUS_ACTIVE   0x00
#define  MSG_POWERSTATUS_GET     0x8F
#define  MSG_POWERSTATUS_SET     0x90
#define  MSG_POWERSTATUS_ON      0x00
#define  MSG_CECVERSION_GET      0x9F
#define  MSG_CECVERSION_SET      0x9E
#define  MSG_CECVERSION_1_4      0x05
#define  MSG_FEATURE_ABRT        0x00
#define  MSG_ABORT               0xFF
#define  MSG_ABRT_REASON         0x00
#define  MSG_VENDOR_CMD_WITH_ID  0xA0
#define  MSG_VENDOR_ID           0x87
#define  MSG_IMGVIEW_ON          0x04
#define  MSG_INACTIVE_SROUCE     0x9d

#define MAX_TRY_LA_ALLOCATION_NUM 0

typedef enum {
	LT9611_NORMAL,
	LT9611_CEC,
	LT9611_HDCP,
	LT9611_MAXs
} LT9611_FIFO_TYPE;

typedef enum : unsigned char {
	LT9611_CEC_LA_ALLOCATION = 0x7f,
	LT9611_CEC_REPORT_PHYSICAL_ADDRESS = MSG_PHYADDR_SET,
	LT9611_CEC_REPORT_VENDOR_ID = MSG_VENDOR_ID,
	LT9611_CEC_REPORT_OSD_NAME = MSG_OSD_SET,
	LT9611_CEC_REPORT_VERSION = MSG_CECVERSION_SET,
	LT9611_CEC_REPORT_POWER_STATUS = MSG_POWERSTATUS_SET,
	LT9611_CEC_FEATURE_ABORT = MSG_FEATURE_ABRT,
	LT9611_CEC_BROADCAST_STANDBY = MSG_STANDBY,
	LT9611_CEC_IMAGE_VIEW_ON = MSG_IMGVIEW_ON,
	LT9611_CEC_ACTIVE_SOURCE = MSG_ACTIVESOURCE_GET,
	LT9611_CEC_INACTIVE = MSG_INACTIVE_SROUCE,
	LT9611_CEC_GET_TV_STATUS = MSG_POWERSTATUS_GET,
	LT9611_CEC_MAX
} LT9611_CEC_CODE;

typedef enum {
	LT9611_NORMAL_COMPLETE,
	LT9611_NORMAL_OUTPUT,
	LT9611_NORMAL_MAX
} LT9611_NORMAL_CODE;

typedef enum {
	LT9611_DIR_OUT,
	LT9611_DIR_IN,
	LT9611_DIR_MAX
} LT9611_DIR;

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
	u32 edid_mode_nums;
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
	u8 cec_tx_data;
	bool cec_en;
	bool cec_support;
	bool cec_hw_support;
	bool cec_status;
	u8 cec_retries_times;
	struct cec_notifier *cec_notifier;
	struct workqueue_struct *cec_wq;
	struct work_struct cec_recv_work;
	struct work_struct cec_transmit_work;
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

typedef enum {
	VIDEO_640x480_60HZ = 0,
	VIDEO_720x480_60HZ,
	VIDEO_1024x600_60HZ,
	VIDEO_1280x720_60HZ,
	VIDEO_1920x1080_30HZ,
	VIDEO_1920x1080_60HZ,
	VIDEO_2560x1440_60HZ,
	VIDEO_3840x2160_30HZ,
	VIDEO_3840x1080_60HZ,
	// VIDEO_720x576_60Hz,
	// VIDEO_800x600_60Hz,
	// VIDEO_1024x768_60Hz,
	// VIDEO_1280x768_60Hz,
	// VIDEO_1280x800_60Hz,
	// VIDEO_1600x1200_60Hz,
	VIDEO_INDEX_MAX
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
static int lt9611_read_cec_msg(struct lt9611 *pdata, struct cec_msg *msg);
static int lt9611_cec_adap_init(struct lt9611 *pdata);
static void lt9611_cec_interrupt_handle(struct lt9611 *pdata);
static int lt9611_get_hpd_status(struct lt9611 *pdata);
static void lt9611_LowPower_mode(struct lt9611 *lt9611, bool on);
static void lt9611_on(struct lt9611 *lt9611, bool on);
static void lt9611_ctl_hdmi_output(struct lt9611 *pdata,bool enable);
static void lt9611_i2s_init(struct lt9611 *lt9611);
static void lt9611_enable_interrupts(struct lt9611 *pdata, enum lt9611_int_type type, bool on);
static void lt9611_read_ext_edid(struct lt9611 *pdata);
static void lt9611_cec_logical_reset(struct lt9611 *pdata);
static void lt9611_clear_interrupts(struct lt9611 *pdata, enum lt9611_int_type type);
static int lt9611_cec_enable(struct cec_adapter *adap, bool enable);
static int lt9611_cec_log_addr(struct cec_adapter *adap, u8 logical_addr);
static int lt9611_cec_send(struct lt9611 *pdata,unsigned int len, u8 *msg);
static void lt9611_cec_frame_retransmission(struct lt9611 *pdata, struct lt9611_cec_msg *cec_msg);
// static void lt9611_cec_la_allocation(struct lt9611 *pdata);
static int lt9611_connector_get_modes(struct drm_connector *connector);
static void lt9611_helper_read_edid(struct lt9611 *pdata);
static void lt9611_irq_init(struct lt9611 *pdata);
static void lt9611_cec_on(struct lt9611 *pdata, bool on);

struct lt9611_cec_msg* get_cec_msg(void);

#endif //LT9611_CEC_H

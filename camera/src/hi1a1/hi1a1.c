// SPDX-License-Identifier: GPL-2.0
/*
 * Minimal V4L2 driver for the SK Hynix Hi-1A1 sensor (ACPI HYV1A11), front
 * camera of the Samsung Galaxy Book S (Intel Lakefield).
 *
 * Register sequences come from the Windows driver (hi1a1.sys). Only the
 * 1292x732 RAW10 mode used by Windows is supported.
 */

#include <linux/acpi.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/regulator/consumer.h>
#include <media/v4l2-cci.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>

#include "hi1a1_regs.h"

#define HI1A1_REG_MODE_SELECT		CCI_REG16(0x0b00)
#define HI1A1_MODE_STANDBY		0x0000
#define HI1A1_MODE_STREAMING		0x0100

#define HI1A1_LINK_FREQ			379200000ULL
#define HI1A1_MCLK			24000000
#define HI1A1_DATA_LANES		1
#define HI1A1_BPP			10

#define HI1A1_WIDTH			1292
#define HI1A1_HEIGHT			732
#define HI1A1_FLL			0x0341
#define HI1A1_LLP			(0x05e0 * 2)

/* Same register layout as the Hi-847 (drivers/media/i2c/hi847.c) */
#define HI1A1_REG_EXPOSURE		CCI_REG16(0x020a)
#define HI1A1_EXPOSURE_MIN		4
#define HI1A1_EXPOSURE_MARGIN		4
#define HI1A1_EXPOSURE_DEFAULT		0x0100	/* modo do Windows usa 0x02a0, que estoura no começo do AGC */
#define HI1A1_REG_ANALOG_GAIN		CCI_REG16(0x0212)
#define HI1A1_AGAIN_MAX			240
#define HI1A1_REG_MWB_GR_GAIN		CCI_REG16(0x0214)
#define HI1A1_REG_MWB_GB_GAIN		CCI_REG16(0x0216)
#define HI1A1_REG_MWB_R_GAIN		CCI_REG16(0x0218)
#define HI1A1_REG_MWB_B_GAIN		CCI_REG16(0x021a)
#define HI1A1_DGAIN_MAX			8191
#define HI1A1_DGAIN_DEFAULT		512

static const s64 hi1a1_link_freqs[] = { HI1A1_LINK_FREQ };

static bool trace;
module_param(trace, bool, 0644);
static bool keep_on;
module_param(keep_on, bool, 0644);
MODULE_PARM_DESC(keep_on, "keep the sensor powered after stream off (test)");
static bool hi1a1_held;
MODULE_PARM_DESC(trace, "Log each power step and wait 600 ms (debug of hangs)");

#define STEP(dev, fmt, ...) do { if (trace) { dev_info(dev, "STEP " fmt "\n", ##__VA_ARGS__); msleep(600); } } while (0)

static const char * const hi1a1_supply_names[] = { "dovdd", "avdd", "dvdd" };

struct hi1a1 {
	struct device *dev;
	struct regmap *regmap;
	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *hblank;

	struct clk *clk;
	struct gpio_desc *reset;
	struct regulator_bulk_data supplies[ARRAY_SIZE(hi1a1_supply_names)];
};

static inline struct hi1a1 *to_hi1a1(struct v4l2_subdev *sd)
{
	return container_of(sd, struct hi1a1, sd);
}

/*
 * The PXP power resource always reports _STA = 1, so the ACPI core never
 * runs _ON. Switch the PMIC rails explicitly.
 */
static void hi1a1_acpi_pxp(struct hi1a1 *hi1a1, bool on)
{
	acpi_handle handle = ACPI_HANDLE(hi1a1->dev);
	acpi_status status;

	if (!handle)
		return;

	status = acpi_evaluate_object(handle, on ? "PXP._ON" : "PXP._OFF",
				      NULL, NULL);
	if (ACPI_FAILURE(status))
		dev_warn(hi1a1->dev, "PXP.%s failed: %s\n", on ? "_ON" : "_OFF",
			 acpi_format_exception(status));
}

static int hi1a1_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct hi1a1 *hi1a1 = to_hi1a1(sd);
	int ret;

	STEP(dev, "power on: regulators");
	ret = regulator_bulk_enable(ARRAY_SIZE(hi1a1->supplies),
				    hi1a1->supplies);
	if (ret)
		return ret;

	STEP(dev, "power on: PXP._ON");
	hi1a1_acpi_pxp(hi1a1, true);
	usleep_range(5000, 6000);

	STEP(dev, "power on: clock");
	ret = clk_prepare_enable(hi1a1->clk);
	if (ret) {
		hi1a1_acpi_pxp(hi1a1, false);
		regulator_bulk_disable(ARRAY_SIZE(hi1a1->supplies),
				       hi1a1->supplies);
		return ret;
	}

	usleep_range(1000, 2000);
	STEP(dev, "power on: reset release");
	gpiod_set_value_cansleep(hi1a1->reset, 0);
	usleep_range(10000, 15000);
	STEP(dev, "power on: done");

	return 0;
}

static int hi1a1_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct hi1a1 *hi1a1 = to_hi1a1(sd);

	gpiod_set_value_cansleep(hi1a1->reset, 1);
	clk_disable_unprepare(hi1a1->clk);
	hi1a1_acpi_pxp(hi1a1, false);
	regulator_bulk_disable(ARRAY_SIZE(hi1a1->supplies), hi1a1->supplies);

	return 0;
}

/*
 * Modes: the native 1292x732 (16:9) from the Windows driver, and a 4:3 crop
 * (976x732) centred with the digital crop start (0x0f04, like FORMAT_X on the
 * Hi-847) and the output width (0x0b12). The offset stays even (Bayer order).
 */
struct hi1a1_mode {
	u32 width;
	u32 height;
	const struct cci_reg_sequence *regs;
	unsigned int num_regs;
};

static const struct cci_reg_sequence hi1a1_mode_976x732_regs[] = {
	{ CCI_REG16(0x0f04), 0x0007 + (HI1A1_WIDTH - 976) / 2 },
	{ CCI_REG16(0x0b12), 976 },
};

static const struct hi1a1_mode hi1a1_modes[] = {
	{ HI1A1_WIDTH, HI1A1_HEIGHT, NULL, 0 },
	{ 976, HI1A1_HEIGHT, hi1a1_mode_976x732_regs,
	  ARRAY_SIZE(hi1a1_mode_976x732_regs) },
};

static const struct hi1a1_mode *hi1a1_find_mode(u32 w, u32 h)
{
	return v4l2_find_nearest_size(hi1a1_modes, ARRAY_SIZE(hi1a1_modes),
				      width, height, w, h);
}

static void hi1a1_fill_fmt_size(struct v4l2_mbus_framefmt *fmt,
				const struct hi1a1_mode *mode)
{
	fmt->width = mode->width;
	fmt->height = mode->height;
	fmt->code = MEDIA_BUS_FMT_SGRBG10_1X10;
	fmt->field = V4L2_FIELD_NONE;
	fmt->colorspace = V4L2_COLORSPACE_RAW;
	fmt->ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->xfer_func = V4L2_XFER_FUNC_NONE;
}

static void hi1a1_fill_fmt(struct v4l2_mbus_framefmt *fmt)
{
	hi1a1_fill_fmt_size(fmt, &hi1a1_modes[0]);
}

static int hi1a1_enable_streams(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state, u32 pad,
				u64 streams_mask)
{
	struct hi1a1 *hi1a1 = to_hi1a1(sd);
	int ret;

	ret = pm_runtime_resume_and_get(hi1a1->dev);
	if (ret)
		return ret;

	STEP(hi1a1->dev, "stream: init regs");
	ret = cci_multi_reg_write(hi1a1->regmap, hi1a1_init_regs,
				  ARRAY_SIZE(hi1a1_init_regs), NULL);
	if (!ret)
		ret = cci_multi_reg_write(hi1a1->regmap,
					  hi1a1_mode_1292x732_regs,
					  ARRAY_SIZE(hi1a1_mode_1292x732_regs),
					  NULL);
	if (!ret) {
		const struct v4l2_mbus_framefmt *f =
			v4l2_subdev_state_get_format(state, 0);
		const struct hi1a1_mode *mode =
			hi1a1_find_mode(f->width, f->height);

		if (mode->regs)
			ret = cci_multi_reg_write(hi1a1->regmap, mode->regs,
						  mode->num_regs, NULL);
	}
	if (!ret)
		ret = __v4l2_ctrl_handler_setup(&hi1a1->ctrls);
	STEP(hi1a1->dev, "stream: mode select streaming (ret %d)", ret);
	if (!ret)
		ret = cci_write(hi1a1->regmap, HI1A1_REG_MODE_SELECT,
				HI1A1_MODE_STREAMING, NULL);
	STEP(hi1a1->dev, "stream: on (ret %d)", ret);
	if (ret) {
		dev_err(hi1a1->dev, "failed to start streaming: %d\n", ret);
		pm_runtime_put(hi1a1->dev);
	}

	return ret;
}

static int hi1a1_disable_streams(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state, u32 pad,
				 u64 streams_mask)
{
	struct hi1a1 *hi1a1 = to_hi1a1(sd);

	cci_write(hi1a1->regmap, HI1A1_REG_MODE_SELECT, HI1A1_MODE_STANDBY,
		  NULL);
	if (keep_on && !hi1a1_held) {
		hi1a1_held = true;	/* keep this reference: sensor stays powered */
		return 0;
	}
	pm_runtime_put(hi1a1->dev);

	return 0;
}

static int hi1a1_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct hi1a1 *hi1a1 = container_of(ctrl->handler, struct hi1a1, ctrls);
	int ret = 0;

	/* only write while powered; the values are applied again at stream on */
	if (!pm_runtime_get_if_in_use(hi1a1->dev))
		return 0;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		cci_write(hi1a1->regmap, HI1A1_REG_EXPOSURE, ctrl->val, &ret);
		break;
	case V4L2_CID_ANALOGUE_GAIN:
		cci_write(hi1a1->regmap, HI1A1_REG_ANALOG_GAIN, ctrl->val, &ret);
		break;
	case V4L2_CID_DIGITAL_GAIN:
		cci_write(hi1a1->regmap, HI1A1_REG_MWB_GR_GAIN, ctrl->val, &ret);
		cci_write(hi1a1->regmap, HI1A1_REG_MWB_GB_GAIN, ctrl->val, &ret);
		cci_write(hi1a1->regmap, HI1A1_REG_MWB_R_GAIN, ctrl->val, &ret);
		cci_write(hi1a1->regmap, HI1A1_REG_MWB_B_GAIN, ctrl->val, &ret);
		break;
	default:
		break;
	}

	pm_runtime_put(hi1a1->dev);

	return ret;
}

static const struct v4l2_ctrl_ops hi1a1_ctrl_ops = {
	.s_ctrl = hi1a1_set_ctrl,
};

static int hi1a1_init_controls(struct hi1a1 *hi1a1)
{
	struct v4l2_ctrl_handler *h = &hi1a1->ctrls;
	struct v4l2_fwnode_device_properties props;
	struct v4l2_ctrl *ctrl;
	u64 pixel_rate = HI1A1_LINK_FREQ * 2 * HI1A1_DATA_LANES / HI1A1_BPP;
	int ret;

	v4l2_ctrl_handler_init(h, 11);

	ctrl = v4l2_ctrl_new_int_menu(h, &hi1a1_ctrl_ops, V4L2_CID_LINK_FREQ,
				      0, 0, hi1a1_link_freqs);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	v4l2_ctrl_new_std(h, &hi1a1_ctrl_ops, V4L2_CID_PIXEL_RATE,
			  pixel_rate, pixel_rate, 1, pixel_rate);

	ctrl = hi1a1->hblank = v4l2_ctrl_new_std(h, &hi1a1_ctrl_ops, V4L2_CID_HBLANK,
				 HI1A1_LLP - HI1A1_WIDTH,
				 HI1A1_LLP - HI1A1_WIDTH, 1,
				 HI1A1_LLP - HI1A1_WIDTH);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	ctrl = v4l2_ctrl_new_std(h, &hi1a1_ctrl_ops, V4L2_CID_VBLANK,
				 HI1A1_FLL - HI1A1_HEIGHT,
				 HI1A1_FLL - HI1A1_HEIGHT, 1,
				 HI1A1_FLL - HI1A1_HEIGHT);
	if (ctrl)
		ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	v4l2_ctrl_new_std(h, &hi1a1_ctrl_ops, V4L2_CID_EXPOSURE,
			  HI1A1_EXPOSURE_MIN, HI1A1_FLL - HI1A1_EXPOSURE_MARGIN, 1,
			  HI1A1_EXPOSURE_DEFAULT);
	v4l2_ctrl_new_std(h, &hi1a1_ctrl_ops, V4L2_CID_ANALOGUE_GAIN,
			  0, HI1A1_AGAIN_MAX, 1, 0);
	v4l2_ctrl_new_std(h, &hi1a1_ctrl_ops, V4L2_CID_DIGITAL_GAIN,
			  1, HI1A1_DGAIN_MAX, 1, HI1A1_DGAIN_DEFAULT);

	ret = v4l2_fwnode_device_parse(hi1a1->dev, &props);
	if (!ret)
		v4l2_ctrl_new_fwnode_properties(h, &hi1a1_ctrl_ops, &props);

	if (h->error)
		return h->error;

	hi1a1->sd.ctrl_handler = h;

	return 0;
}

static int hi1a1_enum_mbus_code(struct v4l2_subdev *sd,
				struct v4l2_subdev_state *state,
				struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index)
		return -EINVAL;
	code->code = MEDIA_BUS_FMT_SGRBG10_1X10;
	return 0;
}

static int hi1a1_enum_frame_size(struct v4l2_subdev *sd,
				 struct v4l2_subdev_state *state,
				 struct v4l2_subdev_frame_size_enum *fse)
{
	if (fse->index >= ARRAY_SIZE(hi1a1_modes) ||
	    fse->code != MEDIA_BUS_FMT_SGRBG10_1X10)
		return -EINVAL;
	fse->min_width = fse->max_width = hi1a1_modes[fse->index].width;
	fse->min_height = fse->max_height = hi1a1_modes[fse->index].height;
	return 0;
}

static int hi1a1_set_fmt(struct v4l2_subdev *sd,
			 struct v4l2_subdev_state *state,
			 struct v4l2_subdev_format *fmt)
{
	struct hi1a1 *hi1a1 = to_hi1a1(sd);
	const struct hi1a1_mode *mode =
		hi1a1_find_mode(fmt->format.width, fmt->format.height);

	hi1a1_fill_fmt_size(&fmt->format, mode);
	*v4l2_subdev_state_get_format(state, 0) = fmt->format;
	if (fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE && hi1a1->hblank) {
		u32 hb = HI1A1_LLP - mode->width;

		__v4l2_ctrl_modify_range(hi1a1->hblank, hb, hb, 1, hb);
	}
	return 0;
}

static int hi1a1_get_selection(struct v4l2_subdev *sd,
			       struct v4l2_subdev_state *state,
			       struct v4l2_subdev_selection *sel)
{
	switch (sel->target) {
	case V4L2_SEL_TGT_CROP: {
		const struct v4l2_mbus_framefmt *f =
			v4l2_subdev_state_get_format(state, 0);

		sel->r.left = (HI1A1_WIDTH - f->width) / 2;
		sel->r.top = 0;
		sel->r.width = f->width;
		sel->r.height = f->height;
		return 0;
	}
	case V4L2_SEL_TGT_CROP_DEFAULT:
	case V4L2_SEL_TGT_CROP_BOUNDS:
	case V4L2_SEL_TGT_NATIVE_SIZE:
		sel->r.left = 0;
		sel->r.top = 0;
		sel->r.width = HI1A1_WIDTH;
		sel->r.height = HI1A1_HEIGHT;
		return 0;
	}
	return -EINVAL;
}

static int hi1a1_init_state(struct v4l2_subdev *sd,
			    struct v4l2_subdev_state *state)
{
	hi1a1_fill_fmt(v4l2_subdev_state_get_format(state, 0));
	return 0;
}

static const struct v4l2_subdev_video_ops hi1a1_video_ops = {
	.s_stream = v4l2_subdev_s_stream_helper,
};

static const struct v4l2_subdev_pad_ops hi1a1_pad_ops = {
	.enum_mbus_code = hi1a1_enum_mbus_code,
	.enum_frame_size = hi1a1_enum_frame_size,
	.get_fmt = v4l2_subdev_get_fmt,
	.set_fmt = hi1a1_set_fmt,
	.get_selection = hi1a1_get_selection,
	.enable_streams = hi1a1_enable_streams,
	.disable_streams = hi1a1_disable_streams,
};

static const struct v4l2_subdev_ops hi1a1_subdev_ops = {
	.video = &hi1a1_video_ops,
	.pad = &hi1a1_pad_ops,
};

static const struct v4l2_subdev_internal_ops hi1a1_internal_ops = {
	.init_state = hi1a1_init_state,
};

static const struct media_entity_operations hi1a1_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static int hi1a1_check_hwcfg(struct device *dev)
{
	struct v4l2_fwnode_endpoint bus_cfg = { .bus_type = V4L2_MBUS_CSI2_DPHY };
	struct fwnode_handle *ep;
	int ret;

	ep = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	if (!ep)
		return dev_err_probe(dev, -EPROBE_DEFER, "no endpoint yet\n");

	ret = v4l2_fwnode_endpoint_alloc_parse(ep, &bus_cfg);
	fwnode_handle_put(ep);
	if (ret)
		return ret;

	v4l2_fwnode_endpoint_free(&bus_cfg);
	return 0;
}

static int hi1a1_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct hi1a1 *hi1a1;
	unsigned int i;
	int ret;

	ret = hi1a1_check_hwcfg(dev);
	if (ret)
		return ret;

	hi1a1 = devm_kzalloc(dev, sizeof(*hi1a1), GFP_KERNEL);
	if (!hi1a1)
		return -ENOMEM;
	hi1a1->dev = dev;

	hi1a1->regmap = devm_cci_regmap_init_i2c(client, 16);
	if (IS_ERR(hi1a1->regmap))
		return PTR_ERR(hi1a1->regmap);

	hi1a1->reset = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(hi1a1->reset))
		return dev_err_probe(dev, PTR_ERR(hi1a1->reset), "reset gpio\n");

	hi1a1->clk = devm_v4l2_sensor_clk_get(dev, NULL);
	if (IS_ERR(hi1a1->clk))
		return dev_err_probe(dev, PTR_ERR(hi1a1->clk), "clock\n");
	if (clk_get_rate(hi1a1->clk) != HI1A1_MCLK)
		dev_warn(dev, "mclk %lu Hz, expected %u\n",
			 clk_get_rate(hi1a1->clk), HI1A1_MCLK);

	for (i = 0; i < ARRAY_SIZE(hi1a1_supply_names); i++)
		hi1a1->supplies[i].supply = hi1a1_supply_names[i];
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(hi1a1->supplies),
				      hi1a1->supplies);
	if (ret)
		return ret;

	v4l2_i2c_subdev_init(&hi1a1->sd, client, &hi1a1_subdev_ops);
	hi1a1->sd.internal_ops = &hi1a1_internal_ops;
	hi1a1->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	hi1a1->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;
	hi1a1->sd.entity.ops = &hi1a1_entity_ops;

	ret = hi1a1_init_controls(hi1a1);
	if (ret)
		goto err_ctrls;

	hi1a1->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&hi1a1->sd.entity, 1, &hi1a1->pad);
	if (ret)
		goto err_ctrls;

	hi1a1->sd.state_lock = hi1a1->ctrls.lock;
	ret = v4l2_subdev_init_finalize(&hi1a1->sd);
	if (ret)
		goto err_entity;

	/* The sensor stays powered off until streaming starts. */
	pm_runtime_set_suspended(dev);
	pm_runtime_enable(dev);

	ret = v4l2_async_register_subdev_sensor(&hi1a1->sd);
	if (ret)
		goto err_pm;

	return 0;

err_pm:
	pm_runtime_disable(dev);
	v4l2_subdev_cleanup(&hi1a1->sd);
err_entity:
	media_entity_cleanup(&hi1a1->sd.entity);
err_ctrls:
	v4l2_ctrl_handler_free(&hi1a1->ctrls);
	return ret;
}

static void hi1a1_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct hi1a1 *hi1a1 = to_hi1a1(sd);

	v4l2_async_unregister_subdev(sd);
	v4l2_subdev_cleanup(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(&hi1a1->ctrls);
	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		hi1a1_power_off(&client->dev);
	pm_runtime_set_suspended(&client->dev);
}

static DEFINE_RUNTIME_DEV_PM_OPS(hi1a1_pm_ops, hi1a1_power_off,
				 hi1a1_power_on, NULL);

static const struct acpi_device_id hi1a1_acpi_ids[] = {
	{ "HYV1A11" },
	{ }
};
MODULE_DEVICE_TABLE(acpi, hi1a1_acpi_ids);

static struct i2c_driver hi1a1_driver = {
	.driver = {
		.name = "hi1a1",
		.acpi_match_table = hi1a1_acpi_ids,
		.pm = pm_ptr(&hi1a1_pm_ops),
	},
	.probe = hi1a1_probe,
	.remove = hi1a1_remove,
};
module_i2c_driver(hi1a1_driver);

MODULE_DESCRIPTION("SK Hynix Hi-1A1 sensor driver (Galaxy Book S)");
MODULE_LICENSE("GPL");

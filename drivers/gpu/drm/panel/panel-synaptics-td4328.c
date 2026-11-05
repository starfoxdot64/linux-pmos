// SPDX-License-Identifier: GPL-2.0-only
// Copyright (c) Anton Bambura <jenneron@protonmail.com>

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regulator/consumer.h>

#include <drm/drm_mipi_dsi.h>
#include <drm/drm_modes.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>

struct synaptics_td4328;

struct synaptics_td4328_panel_desc {
	const struct drm_display_mode *mode;
	unsigned long mode_flags;
	int (*get_resources)(struct synaptics_td4328 *ctx);
	int (*power_on)(struct synaptics_td4328 *ctx);
	void (*power_off)(struct synaptics_td4328 *ctx);
	void (*reset)(struct synaptics_td4328 *ctx);
	void (*init_sequence)(struct mipi_dsi_multi_context *dsi_ctx);
	void (*off_sequence)(struct mipi_dsi_multi_context *dsi_ctx);
};

struct synaptics_td4328 {
	struct drm_panel panel;
	struct mipi_dsi_device *dsi;
	const struct synaptics_td4328_panel_desc *desc;
	struct regulator_bulk_data supplies[3];
	struct gpio_desc *enable_gpio;
	struct gpio_desc *reset_gpio;
	enum drm_panel_orientation orientation;
};

static inline struct synaptics_td4328 *to_synaptics_td4328(struct drm_panel *panel)
{
	return container_of_const(panel, struct synaptics_td4328, panel);
}

static void odin_m0_reset(struct synaptics_td4328 *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(ctx->reset_gpio, 0);
	msleep(80);
}

static int synaptics_td4328_on(struct synaptics_td4328 *ctx)
{
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	ctx->dsi->mode_flags |= MIPI_DSI_MODE_LPM;

	ctx->desc->init_sequence(&dsi_ctx);

	return dsi_ctx.accum_err;
}

static int synaptics_td4328_off(struct synaptics_td4328 *ctx)
{
	struct mipi_dsi_multi_context dsi_ctx = { .dsi = ctx->dsi };

	ctx->dsi->mode_flags &= ~MIPI_DSI_MODE_LPM;

	ctx->desc->off_sequence(&dsi_ctx);

	return dsi_ctx.accum_err;
}

static int odin_m0_power_on(struct synaptics_td4328 *ctx)
{
	int ret;

	ret = regulator_bulk_enable(ARRAY_SIZE(ctx->supplies), ctx->supplies);
	if (ret)
		return ret;

	msleep(20);

	gpiod_set_value_cansleep(ctx->enable_gpio, 1);
	msleep(20);

	return 0;
}

static void odin_m0_power_off(struct synaptics_td4328 *ctx)
{
	gpiod_set_value_cansleep(ctx->reset_gpio, 1);
	gpiod_set_value_cansleep(ctx->enable_gpio, 0);
	regulator_bulk_disable(ARRAY_SIZE(ctx->supplies), ctx->supplies);
}

static int synaptics_td4328_prepare(struct drm_panel *panel)
{
	struct synaptics_td4328 *ctx = to_synaptics_td4328(panel);
	struct device *dev = &ctx->dsi->dev;
	int ret;

	ret = ctx->desc->power_on(ctx);
	if (ret)
		return ret;

	ctx->desc->reset(ctx);

	ret = synaptics_td4328_on(ctx);
	if (ret < 0) {
		dev_err(dev, "Failed to initialize panel: %d\n", ret);
		ctx->desc->power_off(ctx);
		return ret;
	}

	return 0;
}

static int synaptics_td4328_unprepare(struct drm_panel *panel)
{
	struct synaptics_td4328 *ctx = to_synaptics_td4328(panel);
	struct device *dev = &ctx->dsi->dev;
	int ret;

	ret = synaptics_td4328_off(ctx);
	if (ret < 0)
		dev_err(dev, "Failed to un-initialize panel: %d\n", ret);

	ctx->desc->power_off(ctx);

	return 0;
}

static const struct drm_display_mode odin_m0_mode = {
	.clock = (1080 + 60 + 10 + 60) * (1920 + 20 + 8 + 20) * 60 / 1000,
	.hdisplay = 1080,
	.hsync_start = 1080 + 60,
	.hsync_end = 1080 + 60 + 10,
	.htotal = 1080 + 60 + 10 + 60,
	.vdisplay = 1920,
	.vsync_start = 1920 + 20,
	.vsync_end = 1920 + 20 + 8,
	.vtotal = 1920 + 20 + 8 + 20,
	.width_mm = 75,
	.height_mm = 132,
	.type = DRM_MODE_TYPE_DRIVER,
};

static int synaptics_td4328_get_modes(struct drm_panel *panel,
				      struct drm_connector *connector)
{
	struct synaptics_td4328 *ctx = to_synaptics_td4328(panel);

	return drm_connector_helper_get_modes_fixed(connector, ctx->desc->mode);
}

static enum drm_panel_orientation
synaptics_td4328_get_orientation(struct drm_panel *panel)
{
	struct synaptics_td4328 *ctx = to_synaptics_td4328(panel);

	return ctx->orientation;
}

static const struct drm_panel_funcs synaptics_td4328_panel_funcs = {
	.prepare = synaptics_td4328_prepare,
	.unprepare = synaptics_td4328_unprepare,
	.get_modes = synaptics_td4328_get_modes,
	.get_orientation = synaptics_td4328_get_orientation,
};

static int odin_m0_get_resources(struct synaptics_td4328 *ctx)
{
	struct device *dev = &ctx->dsi->dev;
	int ret;

	ctx->supplies[0].supply = "vddio";
	ctx->supplies[1].supply = "vddpos";
	ctx->supplies[2].supply = "vddneg";
	ret = devm_regulator_bulk_get(dev, ARRAY_SIZE(ctx->supplies), ctx->supplies);
	if (ret)
		return dev_err_probe(dev, ret, "Failed to get regulators\n");

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->reset_gpio),
				     "Failed to get reset-gpios\n");

	ctx->enable_gpio = devm_gpiod_get(dev, "enable", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->enable_gpio))
		return dev_err_probe(dev, PTR_ERR(ctx->enable_gpio),
				     "Failed to get enable-gpios\n");

	return 0;
}

static void synaptics_td4328_panel_remove(void *data)
{
	drm_panel_remove(data);
}

static int synaptics_td4328_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct synaptics_td4328 *ctx;
	int ret;

	ctx = devm_drm_panel_alloc(dev, struct synaptics_td4328, panel,
				   &synaptics_td4328_panel_funcs,
				   DRM_MODE_CONNECTOR_DSI);
	if (IS_ERR(ctx))
		return PTR_ERR(ctx);

	ctx->desc = of_device_get_match_data(dev);
	ctx->dsi = dsi;
	mipi_dsi_set_drvdata(dsi, ctx);

	ret = of_drm_get_panel_orientation(dev->of_node, &ctx->orientation);
	if (ret)
		return dev_err_probe(dev, ret, "Failed to get orientation\n");

	ret = ctx->desc->get_resources(ctx);
	if (ret)
		return ret;

	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = ctx->desc->mode_flags;

	ctx->panel.prepare_prev_first = true;

	ret = drm_panel_of_backlight(&ctx->panel);
	if (ret)
		return dev_err_probe(dev, ret, "Failed to get backlight\n");

	drm_panel_add(&ctx->panel);

	ret = devm_add_action_or_reset(dev, synaptics_td4328_panel_remove, &ctx->panel);
	if (ret)
		return ret;

	ret = devm_mipi_dsi_attach(dev, dsi);
	if (ret < 0)
		return dev_err_probe(dev, ret, "Failed to attach to DSI host\n");

	return 0;
}

static void odin_m0_init_sequence(struct mipi_dsi_multi_context *dsi_ctx)
{
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xb0, 0x00);
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xc2,
					 0x01, 0xf7, 0x80, 0x08, 0x68, 0x08,
					 0x0c, 0x10, 0x00, 0x08, 0x70, 0x00,
					 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
					 0x03, 0x83, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xd6, 0x01);
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xb0, 0x03);
	mipi_dsi_dcs_set_column_address_multi(dsi_ctx, 0x0000, 0x0437);
	mipi_dsi_dcs_set_page_address_multi(dsi_ctx, 0x0000, 0x077f);
	mipi_dsi_dcs_set_tear_on_multi(dsi_ctx, MIPI_DSI_DCS_TEAR_MODE_VBLANK);
	mipi_dsi_dcs_exit_sleep_mode_multi(dsi_ctx);
	mipi_dsi_msleep(dsi_ctx, 150);
	mipi_dsi_dcs_set_display_on_multi(dsi_ctx);
	mipi_dsi_msleep(dsi_ctx, 50);
}

static void odin_m0_off_sequence(struct mipi_dsi_multi_context *dsi_ctx)
{
	mipi_dsi_dcs_set_display_off_multi(dsi_ctx);
	mipi_dsi_usleep_range(dsi_ctx, 5000, 6000);
	mipi_dsi_dcs_enter_sleep_mode_multi(dsi_ctx);
	mipi_dsi_msleep(dsi_ctx, 83);
}

static const struct synaptics_td4328_panel_desc odin_m0_desc = {
	.mode = &odin_m0_mode,
	.mode_flags = MIPI_DSI_MODE_NO_EOT_PACKET | MIPI_DSI_CLOCK_NON_CONTINUOUS,
	.get_resources = odin_m0_get_resources,
	.power_on = odin_m0_power_on,
	.power_off = odin_m0_power_off,
	.reset = odin_m0_reset,
	.init_sequence = odin_m0_init_sequence,
	.off_sequence = odin_m0_off_sequence,
};

static void odin_m2_init_sequence(struct mipi_dsi_multi_context *dsi_ctx)
{
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xb0, 0x00);
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xc2,
					 0x01, 0xf7, 0x80, 0x04, 0x68, 0x08,
					 0x09, 0x10, 0x00, 0x08, 0x30, 0x00,
					 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
					 0x02, 0x80, 0x00, 0x00, 0x00);
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xd6, 0x01);
	mipi_dsi_generic_write_seq_multi(dsi_ctx, 0xb0, 0x03);
	mipi_dsi_dcs_set_column_address_multi(dsi_ctx, 0x0000, 0x0437);
	mipi_dsi_dcs_set_page_address_multi(dsi_ctx, 0x0000, 0x077f);
	mipi_dsi_dcs_set_tear_on_multi(dsi_ctx, MIPI_DSI_DCS_TEAR_MODE_VBLANK);
	mipi_dsi_dcs_exit_sleep_mode_multi(dsi_ctx);
	mipi_dsi_msleep(dsi_ctx, 150);
	mipi_dsi_dcs_set_display_on_multi(dsi_ctx);
	mipi_dsi_msleep(dsi_ctx, 50);
}

static const struct synaptics_td4328_panel_desc odin_m2_desc = {
	.mode = &odin_m0_mode,
	.mode_flags = MIPI_DSI_MODE_NO_EOT_PACKET | MIPI_DSI_CLOCK_NON_CONTINUOUS,
	.get_resources = odin_m0_get_resources,
	.power_on = odin_m0_power_on,
	.power_off = odin_m0_power_off,
	.reset = odin_m0_reset,
	.init_sequence = odin_m2_init_sequence,
	.off_sequence = odin_m0_off_sequence,
};

static const struct of_device_id synaptics_td4328_of_match[] = {
	{ .compatible = "ayn,odin-m0-panel", .data = &odin_m0_desc },
	{ .compatible = "ayn,odin-m2-panel", .data = &odin_m2_desc },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, synaptics_td4328_of_match);

static struct mipi_dsi_driver synaptics_td4328_driver = {
	.probe = synaptics_td4328_probe,
	.driver = {
		.name = "panel-synaptics-td4328",
		.of_match_table = synaptics_td4328_of_match,
	},
};
module_mipi_dsi_driver(synaptics_td4328_driver);

MODULE_AUTHOR("Anton Bambura <jenneron@protonmail.com>");
MODULE_DESCRIPTION("DRM driver for Synaptics TD4328 cmd mode dsi panel without DSC");
MODULE_LICENSE("GPL");

// SPDX-License-Identifier: GPL-2.0
/*
 * Qualcomm PMI8998 USB role switch glue
 */

#include <linux/bitops.h>
#include <linux/interrupt.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/slab.h>
#include <linux/usb/role.h>
#include <linux/workqueue.h>

#define USBIN_TYPE_C_STATUS_4_REG	0x0e
#define UFP_DFP_MODE_STATUS_BIT		BIT(7)
#define TYPEC_VBUS_STATUS_BIT		BIT(6)
#define TYPEC_DEBOUNCE_DONE_STATUS_BIT	BIT(4)
#define CC_ATTACHED_BIT			BIT(0)

#define ROLE_DEBOUNCE_MS		100

struct pmi8998_usb_role {
	struct device *dev;
	struct regmap *regmap;
	struct usb_role_switch *role_sw;
	struct delayed_work role_work;
	u32 base;
	enum usb_role role;
};

static enum usb_role pmi8998_usb_role_detect(struct pmi8998_usb_role *role)
{
	unsigned int stat;
	int ret;

	ret = regmap_read(role->regmap, role->base + USBIN_TYPE_C_STATUS_4_REG,
			  &stat);
	if (ret) {
		dev_err(role->dev, "failed to read Type-C status: %d\n", ret);
		return role->role;
	}

	dev_dbg(role->dev, "type-c status4=0x%02x attached=%d vbus=%d debounce=%d dfp=%d\n",
		stat, !!(stat & CC_ATTACHED_BIT), !!(stat & TYPEC_VBUS_STATUS_BIT),
		!!(stat & TYPEC_DEBOUNCE_DONE_STATUS_BIT),
		!!(stat & UFP_DFP_MODE_STATUS_BIT));

	if ((stat & CC_ATTACHED_BIT) && (stat & UFP_DFP_MODE_STATUS_BIT))
		return USB_ROLE_HOST;

	return USB_ROLE_DEVICE;
}

static void pmi8998_usb_role_work(struct work_struct *work)
{
	struct pmi8998_usb_role *role =
		container_of(to_delayed_work(work), struct pmi8998_usb_role,
			     role_work);
	enum usb_role new_role;
	int ret;

	new_role = pmi8998_usb_role_detect(role);
	if (new_role == role->role)
		return;

	ret = usb_role_switch_set_role(role->role_sw, new_role);
	if (ret) {
		dev_err(role->dev, "failed to set USB role %s: %d\n",
			usb_role_string(new_role), ret);
		return;
	}

	dev_dbg(role->dev, "USB role %s -> %s\n",
		usb_role_string(role->role), usb_role_string(new_role));
	role->role = new_role;
}

static irqreturn_t pmi8998_usb_role_irq(int irq, void *data)
{
	struct pmi8998_usb_role *role = data;

	mod_delayed_work(system_power_efficient_wq, &role->role_work,
			 msecs_to_jiffies(ROLE_DEBOUNCE_MS));

	return IRQ_HANDLED;
}

static int pmi8998_usb_role_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *sw_np;
	struct pmi8998_usb_role *role;
	int irq, ret;

	role = devm_kzalloc(dev, sizeof(*role), GFP_KERNEL);
	if (!role)
		return -ENOMEM;

	role->dev = dev;
	role->role = USB_ROLE_NONE;

	role->regmap = dev_get_regmap(dev->parent, NULL);
	if (!role->regmap)
		return dev_err_probe(dev, -ENODEV, "failed to get regmap\n");

	ret = of_property_read_u32(dev->of_node, "reg", &role->base);
	if (ret)
		return dev_err_probe(dev, ret, "failed to read reg\n");

	sw_np = of_parse_phandle(dev->of_node, "role-switch", 0);
	if (!sw_np)
		return dev_err_probe(dev, -EINVAL, "missing role-switch\n");

	role->role_sw = usb_role_switch_find_by_fwnode(of_fwnode_handle(sw_np));
	of_node_put(sw_np);
	if (IS_ERR_OR_NULL(role->role_sw)) {
		ret = role->role_sw ? PTR_ERR(role->role_sw) : -EPROBE_DEFER;
		return dev_err_probe(dev, ret, "failed to get role switch\n");
	}

	INIT_DELAYED_WORK(&role->role_work, pmi8998_usb_role_work);

	irq = platform_get_irq_byname(pdev, "type-c-change");
	if (irq < 0) {
		ret = irq;
		goto put_role_sw;
	}

	ret = devm_request_threaded_irq(dev, irq, NULL, pmi8998_usb_role_irq,
					IRQF_ONESHOT, "type-c-change", role);
	if (ret)
		goto put_role_sw;

	platform_set_drvdata(pdev, role);
	queue_delayed_work(system_power_efficient_wq, &role->role_work, 0);

	return 0;

put_role_sw:
	usb_role_switch_put(role->role_sw);
	return ret;
}

static void pmi8998_usb_role_remove(struct platform_device *pdev)
{
	struct pmi8998_usb_role *role = platform_get_drvdata(pdev);

	cancel_delayed_work_sync(&role->role_work);
	usb_role_switch_put(role->role_sw);
}

static const struct of_device_id pmi8998_usb_role_of_match[] = {
	{ .compatible = "qcom,pmi8998-usb-role-switch" },
	{ }
};
MODULE_DEVICE_TABLE(of, pmi8998_usb_role_of_match);

static struct platform_driver pmi8998_usb_role_driver = {
	.probe = pmi8998_usb_role_probe,
	.remove = pmi8998_usb_role_remove,
	.driver = {
		.name = "qcom-pmi8998-usb-role-switch",
		.of_match_table = pmi8998_usb_role_of_match,
	},
};
module_platform_driver(pmi8998_usb_role_driver);

MODULE_DESCRIPTION("Qualcomm PMI8998 USB role switch glue");
MODULE_AUTHOR("Anton Bambura <jenneron@protonmail.com>");
MODULE_LICENSE("GPL");

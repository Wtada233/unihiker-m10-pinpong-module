// SPDX-License-Identifier: GPL-2.0
/*
 * Virtual GPIO (200..247) and ADC IIO devices, reconstructed from the
 * vendor pinpong module and adapted to mainline Linux 7.4.
 */

#include "pinpong.h"

static void pp_dev_release_notify(struct device *dev) { }

/* ---------------- virtual GPIO ---------------- */
struct virt_gpio_plat_data_s {
	int base_gpio;
	int gpio_num;
};

struct virt_gpio_chip_s {
	spinlock_t reg_lock;
	u64 gpio_dir;
	u64 gpio_in;
	u64 gpio_out;
	u64 gpio_irq;
	struct gpio_chip chip;
};

static struct virt_gpio_plat_data_s virt_gpio_data = {
	.base_gpio = 200,
	.gpio_num = 48,
};

static ssize_t vgpio_out_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct virt_gpio_chip_s *vc = dev_get_drvdata(dev);

	return sprintf(buf, "%lld\n", vc->gpio_out);
}

static ssize_t vgpio_in_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct virt_gpio_chip_s *vc = dev_get_drvdata(dev);

	return sprintf(buf, "%lld\n", vc->gpio_in);
}

static ssize_t vgpio_dir_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct virt_gpio_chip_s *vc = dev_get_drvdata(dev);

	return sprintf(buf, "%lld\n", vc->gpio_dir);
}

static ssize_t vgpio_in_store(struct device *dev,
			      struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct virt_gpio_chip_s *vc = dev_get_drvdata(dev);
	u64 val;

	if (kstrtou64(buf, 10, &val))
		return -EINVAL;
	vc->gpio_in = val;
	return count;
}

static DEVICE_ATTR(vgpio_out, 0444, vgpio_out_show, NULL);
static DEVICE_ATTR(vgpio_in, 0644, vgpio_in_show, vgpio_in_store);
static DEVICE_ATTR(vgpio_dir, 0444, vgpio_dir_show, NULL);

static struct attribute *virt_gpio_attrs[] = {
	&dev_attr_vgpio_out.attr,
	&dev_attr_vgpio_in.attr,
	&dev_attr_vgpio_dir.attr,
	NULL,
};

static const struct attribute_group virt_gpio_attr_group = {
	.attrs = virt_gpio_attrs,
};

static int gpio_send_cmd(u8 cmd, const u8 *payload, u8 plen,
			 u8 *rx_buf)
{
	return pp_exchange(4, cmd, payload, plen, rx_buf, 6);
}

static int virt_gpio_request(struct gpio_chip *chip, unsigned int offset)
{
	u8 payload[1], rx_buf[6];

	if (offset >= chip->ngpio)
		return -EINVAL;
	payload[0] = offset;
	return gpio_send_cmd(1, payload, 1, rx_buf) < 0 ? -EINVAL : 0;
}

static void virt_gpio_free(struct gpio_chip *chip, unsigned int offset)
{
	u8 payload[1], rx_buf[6];

	if (offset >= chip->ngpio)
		return;
	payload[0] = offset;
	gpio_send_cmd(5, payload, 1, rx_buf);
}

static int virt_gpio_direction_input(struct gpio_chip *chip,
				     unsigned int offset)
{
	u8 payload[3] = { offset, 2, 0 };
	u8 rx_buf[6];

	if (offset >= chip->ngpio)
		return -EINVAL;
	return gpio_send_cmd(2, payload, 3, rx_buf) < 0 ? -EINVAL : 0;
}

static int virt_gpio_direction_output(struct gpio_chip *chip,
				      unsigned int offset, int value)
{
	u8 payload[3] = { offset, 1, value != 0 };
	u8 rx_buf[6];

	if (offset >= chip->ngpio)
		return -EINVAL;
	return gpio_send_cmd(2, payload, 3, rx_buf) < 0 ? -EINVAL : 0;
}

static int virt_gpio_set(struct gpio_chip *chip, unsigned int offset,
			 int value)
{
	u8 payload[3] = { offset, 3, value != 0 };
	u8 rx_buf[6];

	if (offset >= chip->ngpio)
		return 0;
	gpio_send_cmd(2, payload, 3, rx_buf);
	return 0;
}

static int virt_gpio_get(struct gpio_chip *chip, unsigned int offset)
{
	u8 payload[1], rx_buf[6];

	if (offset >= chip->ngpio)
		return -EINVAL;
	payload[0] = offset;
	if (gpio_send_cmd(3, payload, 1, rx_buf) < 0)
		return -EINVAL;
	return rx_buf[3];
}

static int pp_gpio_probe(struct platform_device *pdev)
{
	struct virt_gpio_plat_data_s *pdata = dev_get_platdata(&pdev->dev);
	struct virt_gpio_chip_s *vc;
	int ret;

	if (!pdata)
		return -EINVAL;
	vc = devm_kzalloc(&pdev->dev, sizeof(*vc), GFP_KERNEL);
	if (!vc)
		return -ENOMEM;
	spin_lock_init(&vc->reg_lock);
	vc->chip.parent = &pdev->dev;
	vc->chip.owner = THIS_MODULE;
	vc->chip.base = pdata->base_gpio;
	vc->chip.ngpio = pdata->gpio_num;
	vc->chip.label = "pinpong-gpio";
	vc->chip.can_sleep = true;
	vc->chip.direction_input = virt_gpio_direction_input;
	vc->chip.direction_output = virt_gpio_direction_output;
	vc->chip.get = virt_gpio_get;
	vc->chip.set = virt_gpio_set;
	vc->chip.request = virt_gpio_request;
	vc->chip.free = virt_gpio_free;
	platform_set_drvdata(pdev, vc);
	ret = gpiochip_add_data(&vc->chip, NULL);
	if (ret)
		return ret;
	ret = sysfs_create_group(&pdev->dev.kobj, &virt_gpio_attr_group);
	if (ret) {
		gpiochip_remove(&vc->chip);
		return ret;
	}
	return 0;
}

static void pp_gpio_remove(struct platform_device *pdev)
{
	struct virt_gpio_chip_s *vc = platform_get_drvdata(pdev);

	sysfs_remove_group(&pdev->dev.kobj, &virt_gpio_attr_group);
	gpiochip_remove(&vc->chip);
}

static struct platform_device pp_gpio_pdev = {
	.name = "pinpong-gpio",
	.id = -1,
	.dev = {
		.platform_data = &virt_gpio_data,
		.release = pp_dev_release_notify,
	},
};

static struct platform_driver pp_gpio_pdrv = {
	.probe = pp_gpio_probe,
	.remove = pp_gpio_remove,
	.driver.name = "pinpong-gpio",
};

int pinpong_linux_gpio_init(void)
{
	int ret = platform_device_register(&pp_gpio_pdev);

	if (!ret)
		ret = platform_driver_register(&pp_gpio_pdrv);
	if (ret)
		platform_device_unregister(&pp_gpio_pdev);
	return ret;
}

void pinpong_linux_gpio_exit(void)
{
	platform_driver_unregister(&pp_gpio_pdrv);
	platform_device_unregister(&pp_gpio_pdev);
}

/* ---------------- ADC ---------------- */
struct pinpong_adc_priv {
	int remap_number;
};

static struct platform_device *adc_pdev;
static struct iio_dev *indio_dev[10];
static bool registered_flag[10];

static int adc_read_raw(struct iio_dev *indio,
			const struct iio_chan_spec *chan,
			int *val, int *val2, long mask)
{
	struct pinpong_adc_priv *p = iio_priv(indio);
	u8 data[1], tx[16], rx_buf[20];
	int ret;

	if (mask != IIO_CHAN_INFO_RAW)
		return -EINVAL;
	if (p->remap_number < 0) {
		*val = 0;
		return IIO_VAL_INT;
	}
	data[0] = p->remap_number;
	protocol_default_init(tx, data, 1, 6, 3, get_random_u8());
	mutex_lock(&uart_mutex);
	pinpong_control_uart_write((char *)tx, 6);
	ret = pinpong_control_uart_read((char *)rx_buf, 7);
	mutex_unlock(&uart_mutex);
	if (ret != 7 ||
	    anaysis_reply_data(rx_buf, 7, tx[0], tx[5], tx[2]) == -1) {
		*val = 0;
		return IIO_VAL_INT;
	}
	*val = rx_buf[4] | (rx_buf[3] << 8);
	return IIO_VAL_INT;
}

static const struct iio_info adc_info = {
	.read_raw = adc_read_raw,
};

static struct iio_chan_spec adc_one_ch = {
	.type = IIO_VOLTAGE,
	.indexed = 1,
	.channel = 0,
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
	.datasheet_name = "channel0",
};

static void unregister_all_iio(void)
{
	int i;

	for (i = 0; i < 10; i++) {
		if (registered_flag[i] && indio_dev[i]) {
			iio_device_unregister(indio_dev[i]);
			registered_flag[i] = false;
			indio_dev[i] = NULL;
		}
	}
}

static int register_one_iio(int idx)
{
	struct iio_dev *indio;
	struct pinpong_adc_priv *p;
	int remap;
	int ret;

	if (registered_flag[idx])
		return 0;
	/* Mainline already registers the built-in rk3308 saradc as
	 * iio:device0, so our devices land on iio:device1..10.  Keep the
	 * historical pinpong mapping where iio:deviceN is GD32 ADC N
	 * (device1 is the unused null channel).
	 */
	remap = idx == 0 ? -1 : idx + 1;
	indio = devm_iio_device_alloc(&adc_pdev->dev, sizeof(*p));
	if (!indio)
		return -ENOMEM;
	p = iio_priv(indio);
	p->remap_number = remap;
	indio->dev.parent = &adc_pdev->dev;
	indio->modes = INDIO_DIRECT_MODE;
	indio->info = &adc_info;
	indio->channels = &adc_one_ch;
	indio->num_channels = 1;
	if (remap == -1)
		indio->name = devm_kasprintf(&adc_pdev->dev, GFP_KERNEL,
					     "pinpong-adc-null");
	else
		indio->name = devm_kasprintf(&adc_pdev->dev, GFP_KERNEL,
					     "pinpong-adc-%d", remap);
	if (!indio->name)
		return -ENOMEM;
	ret = iio_device_register(indio);
	if (ret)
		return ret;
	indio_dev[idx] = indio;
	registered_flag[idx] = true;
	return 0;
}

static int pp_adc_probe(struct platform_device *pdev)
{
	int i, ret;

	adc_pdev = pdev;
	for (i = 0; i < 10; i++) {
		ret = register_one_iio(i);
		if (ret) {
			unregister_all_iio();
			return ret;
		}
	}
	return 0;
}

static void pp_adc_remove(struct platform_device *pdev)
{
	unregister_all_iio();
}

static struct platform_device pp_adc_pdev = {
	.name = "pinpong-adc",
	.id = -1,
	.dev.release = pp_dev_release_notify,
};

static struct platform_driver pp_adc_pdrv = {
	.probe = pp_adc_probe,
	.remove = pp_adc_remove,
	.driver.name = "pinpong-adc",
};

int pinpong_linux_adc_init(void)
{
	int ret = platform_device_register(&pp_adc_pdev);

	if (!ret)
		ret = platform_driver_register(&pp_adc_pdrv);
	if (ret)
		platform_device_unregister(&pp_adc_pdev);
	return ret;
}

void pinpong_linux_adc_exit(void)
{
	platform_driver_unregister(&pp_adc_pdrv);
	platform_device_unregister(&pp_adc_pdev);
}

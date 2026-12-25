// SPDX-License-Identifier: GPL-2.0
/*
 * Character-device peripherals provided by the pinpong GD32 firmware:
 * WS2812, buzzer, DHT, DS18B20, ICM20689, SR04, GP2Y1010AU and IR.
 * Reconstructed from the vendor module and adapted to mainline Linux 7.4.
 */

#include "pinpong.h"

struct pp_chr {
	dev_t dev;
	struct cdev cdev;
	struct class *cls;
	const char *devname;
	const struct file_operations *fops;
	int count;
};

static int pp_chr_register(struct pp_chr *c, const char *name,
			   const char *clsname, const char *devname,
			   const struct file_operations *fops, int count)
{
	int ret;

	ret = alloc_chrdev_region(&c->dev, 0, count, name);
	if (ret)
		return ret;
	cdev_init(&c->cdev, fops);
	c->cdev.owner = THIS_MODULE;
	ret = cdev_add(&c->cdev, c->dev, count);
	if (ret)
		goto err_region;
	c->cls = class_create(clsname);
	if (IS_ERR(c->cls)) {
		ret = PTR_ERR(c->cls);
		goto err_cdev;
	}
	if (IS_ERR(device_create(c->cls, NULL, c->dev, NULL, devname))) {
		ret = -ENODEV;
		goto err_class;
	}
	c->devname = devname;
	c->fops = fops;
	c->count = count;
	return 0;
err_class:
	class_destroy(c->cls);
err_cdev:
	cdev_del(&c->cdev);
err_region:
	unregister_chrdev_region(c->dev, count);
	return ret;
}

static void pp_chr_unregister(struct pp_chr *c)
{
	int i;

	for (i = 0; i < c->count; i++)
		device_destroy(c->cls, c->dev + i);
	class_destroy(c->cls);
	cdev_del(&c->cdev);
	unregister_chrdev_region(c->dev, c->count);
}

static ssize_t pp_copy_from_user(void *dst, const char __user *src, size_t n)
{
	if (copy_from_user(dst, src, n))
		return -EFAULT;
	return n;
}

/* ---------------- WS2812 (/dev/ws_2812) ---------------- */
struct pp_2812_data { u8 data[4]; };
static struct pp_2812_data pp_2812_data;
static struct pp_chr pp_2812_chr;

static int pp_2812_open(struct inode *node, struct file *filp)
{
	filp->private_data = &pp_2812_data;
	return 0;
}

static int pp_2812_close(struct inode *node, struct file *filp)
{
	return 0;
}

static ssize_t pp_2812_write(struct file *file, const char __user *buf,
			     size_t size, loff_t *off)
{
	u8 data[55], tx[55], rx_buf[55];
	int ret;

	if (!buf || size == 0)
		return 0;
	if (size > 55)
		return -EINVAL;
	if (pp_copy_from_user(data, buf, size) < 0)
		return -EFAULT;
	protocol_default_init(tx, data, size, 7, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, size + 5);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[size + 4], tx[2]) != 0)
		return -EBADMSG;
	return size;
}

static ssize_t pp_2812_read(struct file *file, char __user *buf,
			    size_t size, loff_t *off)
{
	struct pp_2812_data *d = file->private_data;

	if (!d)
		return -EIO;
	if (!buf || size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	d->data[0]++;
	if (copy_to_user(buf, d, size))
		return -EFAULT;
	return size;
}

static const struct file_operations pp_2812_fops = {
	.owner = THIS_MODULE,
	.open = pp_2812_open,
	.release = pp_2812_close,
	.read = pp_2812_read,
	.write = pp_2812_write,
};

int pinpong_linux_2812_init(void)
{
	memset(&pp_2812_data, 0, sizeof(pp_2812_data));
	return pp_chr_register(&pp_2812_chr, "pinpong_2812",
			       "pinpong_2812_class", "ws_2812",
			       &pp_2812_fops, 1);
}

void pinpong_linux_2812_exit(void)
{
	pp_chr_unregister(&pp_2812_chr);
}

/* ---------------- buzzer (/dev/buzzer) ---------------- */
static struct pp_chr pp_buzzer_chr;

static int pp_buzzer_cmd(u8 cmd, const u8 *payload, u8 plen)
{
	u8 tx[25], rx_buf[25];
	ssize_t w;

	protocol_default_init(tx, (u8 *)payload, plen, 11, cmd, get_random_u8());
	mutex_lock(&uart_mutex);
	w = pinpong_control_uart_write((char *)tx, plen + 5);
	if (w >= 0)
		w = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (w < 0)
		return (int)w;
	if (w != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[plen + 4], tx[2]) != 0)
		return -EFAULT;
	return 0;
}

static int pp_buzzer_open(struct inode *node, struct file *file)
{
	u8 data[1] = { 1 };

	return pp_buzzer_cmd(1, data, 1);
}

static int pp_buzzer_close(struct inode *node, struct file *file)
{
	u8 data[1] = { 1 };

	return pp_buzzer_cmd(5, data, 1);
}

static ssize_t pp_buzzer_write(struct file *file, const char __user *buf,
			       size_t size, loff_t *off)
{
	u8 data[25], tx[25], rx_buf[6];
	int ret;

	if (!buf || size > 25)
		return -EINVAL;
	if (size && pp_copy_from_user(data, buf, size) < 0)
		return -EFAULT;
	protocol_default_init(tx, data, size, 11, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, size + 5);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[size + 4], tx[2]) != 0)
		return -EFAULT;
	return size;
}

static ssize_t pp_buzzer_read(struct file *file, char __user *buf,
			      size_t size, loff_t *off)
{
	u8 data[1] = { 0 }, tx[6], rx_buf[6];
	int ret;

	if (size != 1)
		return -EINVAL;
	protocol_default_init(tx, data, 1, 11, 3, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 6);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[5], tx[2]) < 0)
		return -EIO;
	if (copy_to_user(buf, rx_buf + 3, 1))
		return -EFAULT;
	return 1;
}

static const struct file_operations pp_buzzer_fops = {
	.owner = THIS_MODULE,
	.open = pp_buzzer_open,
	.release = pp_buzzer_close,
	.read = pp_buzzer_read,
	.write = pp_buzzer_write,
};

int pinpong_linux_buzzer_init(void)
{
	return pp_chr_register(&pp_buzzer_chr, "pinpong_buzzer",
			       "pinpong_buzzer_class", "buzzer",
			       &pp_buzzer_fops, 1);
}

void pinpong_linux_buzzer_exit(void)
{
	pp_chr_unregister(&pp_buzzer_chr);
}

/* ---------------- DHT (/dev/dht) ---------------- */
struct pp_dht_data { u8 data[4]; };
static struct pp_dht_data pp_dht_data;
static struct pp_chr pp_dht_chr;

static int pp_dht_open(struct inode *node, struct file *filp)
{
	filp->private_data = &pp_dht_data;
	return 0;
}

static int pp_dht_close(struct inode *node, struct file *filp)
{
	return 0;
}

static ssize_t pp_dht_write(struct file *file, const char __user *buf,
			    size_t size, loff_t *off)
{
	u8 data[55], tx[55], rx_buf[55];
	int ret;

	if (size < 1 || size > 55)
		return -EINVAL;
	if (pp_copy_from_user(data, buf, size) < 0)
		return -EFAULT;
	protocol_default_init(tx, data, size, 9, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, size + 5);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[size + 4], tx[2]) != 0)
		return -EFAULT;
	return size;
}

static ssize_t pp_dht_read(struct file *file, char __user *buf,
			   size_t size, loff_t *off)
{
	struct pp_dht_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_to_user(buf, d, size))
		return -EFAULT;
	return size;
}

static long pp_dht_ioctl(struct file *file, unsigned int cmd,
			 unsigned long arg)
{
	struct pp_dht_data *d = file->private_data;
	u8 mydata[4], tx[55], rx_buf[55];
	int ret;

	if (!d)
		return -EFAULT;
	if (cmd != 0x40044403)
		return -ENOTTY;
	if (copy_from_user(mydata, (void __user *)arg, 4))
		return -EFAULT;
	protocol_default_init(tx, mydata, 4, 9, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 9);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 9);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != 9) {
		if (copy_to_user((void __user *)arg, d, 4))
			return -EFAULT;
		return 0;
	}
	if (anaysis_reply_data(rx_buf, 9, tx[0], tx[8], tx[2]) == 0)
		memcpy(mydata, rx_buf + 3, 4);
	else
		memcpy(mydata, d, 4);
	if (copy_to_user((void __user *)arg, mydata, 4))
		return -EFAULT;
	return 0;
}

static const struct file_operations pp_dht_fops = {
	.owner = THIS_MODULE,
	.open = pp_dht_open,
	.release = pp_dht_close,
	.read = pp_dht_read,
	.write = pp_dht_write,
	.unlocked_ioctl = pp_dht_ioctl,
};

int pinpong_linux_dht_init(void)
{
	memset(&pp_dht_data, 0, sizeof(pp_dht_data));
	return pp_chr_register(&pp_dht_chr, "pinpong_dht",
			       "pinpong_dht_class", "dht",
			       &pp_dht_fops, 1);
}

void pinpong_linux_dht_exit(void)
{
	pp_chr_unregister(&pp_dht_chr);
}

/* ---------------- DS18B20 (/dev/ds18b20) ---------------- */
struct pp_ds_data { u8 data[4]; };
static struct pp_ds_data pp_ds_data;
static struct pp_chr pp_ds_chr;

static int pp_ds_open(struct inode *node, struct file *filp)
{
	filp->private_data = &pp_ds_data;
	return 0;
}

static int pp_ds_close(struct inode *node, struct file *filp)
{
	return 0;
}

static ssize_t pp_ds_read(struct file *file, char __user *buf,
			  size_t size, loff_t *off)
{
	struct pp_ds_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_to_user(buf, d, size))
		return -EFAULT;
	return size;
}

static ssize_t pp_ds_write(struct file *file, const char __user *buf,
			   size_t size, loff_t *off)
{
	struct pp_ds_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_from_user(d, buf, size))
		return -EFAULT;
	return size;
}

static long pp_ds_ioctl(struct file *file, unsigned int cmd,
			unsigned long arg)
{
	struct pp_ds_data *d = file->private_data;
	u8 mydata[4], tx[55], rx_buf[55];
	int ret;

	if (!d)
		return -EFAULT;
	if (cmd != 0x40044400)
		return -ENOTTY;
	if (copy_from_user(mydata, (void __user *)arg, 4))
		return -EFAULT;
	protocol_default_init(tx, mydata, 4, 12, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 9);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 9);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != 9) {
		if (copy_to_user((void __user *)arg, d, 4))
			return -EFAULT;
		return 0;
	}
	if (anaysis_reply_data(rx_buf, 9, tx[0], tx[8], tx[2]) == 0)
		memcpy(mydata, rx_buf + 3, 4);
	else
		memcpy(mydata, d, 4);
	if (copy_to_user((void __user *)arg, mydata, 4))
		return -EFAULT;
	return 0;
}

static const struct file_operations pp_ds_fops = {
	.owner = THIS_MODULE,
	.open = pp_ds_open,
	.release = pp_ds_close,
	.read = pp_ds_read,
	.write = pp_ds_write,
	.unlocked_ioctl = pp_ds_ioctl,
};

int pinpong_linux_ds18b20_init(void)
{
	memset(&pp_ds_data, 0, sizeof(pp_ds_data));
	return pp_chr_register(&pp_ds_chr, "pinpong_ds18b20",
			       "pinpong_ds18b20_class", "ds18b20",
			       &pp_ds_fops, 1);
}

void pinpong_linux_ds18b20_exit(void)
{
	pp_chr_unregister(&pp_ds_chr);
}

/* ---------------- ICM20689 (/dev/icm20689) ---------------- */
static struct pp_chr pp_icm_chr;

static int pp_icm_open(struct inode *node, struct file *file)
{
	return 0;
}

static int pp_icm_close(struct inode *node, struct file *file)
{
	return 0;
}

static ssize_t pp_icm_write(struct file *file, const char __user *ubuf,
			    size_t size, loff_t *ppos)
{
	return size;
}

static ssize_t pp_icm_read(struct file *file, char __user *ubuf,
			   size_t size, loff_t *ppos)
{
	u8 data[2], tx[32];
	u8 *rx;
	size_t rx_len;
	int ret;

	if (size < 1 || size > 20)
		return -EINVAL;
	data[0] = size;
	rx_len = size + 5;
	protocol_default_init(tx, data, 1, 15, 3, get_random_u8());
	rx = kmalloc(rx_len, GFP_KERNEL);
	if (!rx)
		return -ENOMEM;
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 6);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx, rx_len);
	mutex_unlock(&uart_mutex);
	if (ret < 0) {
		kfree(rx);
		return ret;
	}
	if (ret != rx_len) {
		kfree(rx);
		return -EIO;
	}
	if (anaysis_reply_data(rx, rx_len, tx[0], tx[5], tx[2]) != 0) {
		kfree(rx);
		return -EIO;
	}
	if (copy_to_user(ubuf, rx + 3, size)) {
		kfree(rx);
		return -EFAULT;
	}
	kfree(rx);
	return size;
}

static const struct file_operations pp_icm_fops = {
	.owner = THIS_MODULE,
	.open = pp_icm_open,
	.release = pp_icm_close,
	.read = pp_icm_read,
	.write = pp_icm_write,
};

int pinpong_linux_icm20689_init(void)
{
	return pp_chr_register(&pp_icm_chr, "pinpong_icm20689",
			       "pinpong_icm20689_class", "icm20689",
			       &pp_icm_fops, 1);
}

void pinpong_linux_icm20689_exit(void)
{
	pp_chr_unregister(&pp_icm_chr);
}

/* ---------------- SR04 (/dev/sr04) ---------------- */
struct pp_sr04_data { u8 data[4]; };
static struct pp_sr04_data pp_sr04_data;
static struct pp_chr pp_sr04_chr;

static int pp_sr04_open(struct inode *node, struct file *filp)
{
	filp->private_data = &pp_sr04_data;
	return 0;
}

static int pp_sr04_close(struct inode *node, struct file *filp)
{
	return 0;
}

static ssize_t pp_sr04_read(struct file *file, char __user *buf,
			    size_t size, loff_t *off)
{
	struct pp_sr04_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_to_user(buf, d, size))
		return -EFAULT;
	return size;
}

static ssize_t pp_sr04_write(struct file *file, const char __user *buf,
			     size_t size, loff_t *off)
{
	struct pp_sr04_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_from_user(d, buf, size))
		return -EFAULT;
	return size;
}

static long pp_sr04_ioctl(struct file *file, unsigned int cmd,
			  unsigned long arg)
{
	struct pp_sr04_data *d = file->private_data;
	u8 mydata[4], tx[55], rx_buf[55];
	int ret;

	if (!d)
		return -EFAULT;
	if (cmd != 0x40045301)
		return -ENOTTY;
	if (copy_from_user(mydata, (void __user *)arg, 4))
		return -EFAULT;
	protocol_default_init(tx, mydata, 4, 8, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 9);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 7);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret == 7 && anaysis_reply_data(rx_buf, 7, tx[0], tx[8], tx[2]) == 0) {
		mydata[0] = rx_buf[3];
		mydata[1] = rx_buf[4];
	} else {
		memcpy(mydata, d, 2);
	}
	if (copy_to_user((void __user *)arg, mydata, 2))
		return -EFAULT;
	return 0;
}

static const struct file_operations pp_sr04_fops = {
	.owner = THIS_MODULE,
	.open = pp_sr04_open,
	.release = pp_sr04_close,
	.read = pp_sr04_read,
	.write = pp_sr04_write,
	.unlocked_ioctl = pp_sr04_ioctl,
};

int pinpong_linux_sr04_init(void)
{
	memset(&pp_sr04_data, 0, sizeof(pp_sr04_data));
	return pp_chr_register(&pp_sr04_chr, "pinpong_sr04",
			       "pinpong_sr04_class", "sr04",
			       &pp_sr04_fops, 1);
}

void pinpong_linux_sr04_exit(void)
{
	pp_chr_unregister(&pp_sr04_chr);
}

/* ---------------- GP2Y1010AU (/dev/gp2y1010au) ---------------- */
struct pp_gp2y_data { u8 data[4]; };
static struct pp_gp2y_data pp_gp2y_data;
static struct pp_chr pp_gp2y_chr;

static int pp_gp2y_open(struct inode *node, struct file *filp)
{
	filp->private_data = &pp_gp2y_data;
	return 0;
}

static int pp_gp2y_close(struct inode *node, struct file *filp)
{
	return 0;
}

static ssize_t pp_gp2y_read(struct file *file, char __user *buf,
			    size_t size, loff_t *off)
{
	struct pp_gp2y_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_to_user(buf, d, size))
		return -EFAULT;
	return size;
}

static ssize_t pp_gp2y_write(struct file *file, const char __user *buf,
			     size_t size, loff_t *off)
{
	struct pp_gp2y_data *d = file->private_data;

	if (!d)
		return -EFAULT;
	if (size == 0)
		return 0;
	if (size >= 5)
		return -EINVAL;
	if (copy_from_user(d, buf, size))
		return -EFAULT;
	return size;
}

static long pp_gp2y_ioctl(struct file *file, unsigned int cmd,
			  unsigned long arg)
{
	struct pp_gp2y_data *d = file->private_data;
	u8 mydata[4], tx[55], rx_buf[55];
	int ret;

	if (!d)
		return -EFAULT;
	if (cmd != 0x40044700)
		return -ENOTTY;
	if (copy_from_user(mydata, (void __user *)arg, 4))
		return -EFAULT;
	protocol_default_init(tx, mydata, 4, 16, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 9);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 7);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret == 7 && anaysis_reply_data(rx_buf, 7, tx[0], tx[8], tx[2]) == 0) {
		mydata[0] = rx_buf[3];
		mydata[1] = rx_buf[4];
	} else {
		memcpy(mydata, d, 2);
	}
	if (copy_to_user((void __user *)arg, mydata, 4))
		return -EFAULT;
	return 0;
}

static const struct file_operations pp_gp2y_fops = {
	.owner = THIS_MODULE,
	.open = pp_gp2y_open,
	.release = pp_gp2y_close,
	.read = pp_gp2y_read,
	.write = pp_gp2y_write,
	.unlocked_ioctl = pp_gp2y_ioctl,
};

int pinpong_linux_gp2y_init(void)
{
	memset(&pp_gp2y_data, 0, sizeof(pp_gp2y_data));
	return pp_chr_register(&pp_gp2y_chr, "pinpong_gp2y",
			       "pinpong_gp2y_class", "gp2y1010au",
			       &pp_gp2y_fops, 1);
}

void pinpong_linux_gp2y_exit(void)
{
	pp_chr_unregister(&pp_gp2y_chr);
}

/* ---------------- IR (/dev/ir_send, /dev/ir_recv) ---------------- */
struct pp_ir_data { u8 data[10]; };
static struct pp_chr pp_ir_chr;

static u8 pp_ir_type(struct file *file)
{
	unsigned int minor = MINOR(file_inode(file)->i_rdev);

	return minor ? 14 : 13;
}

static int pp_ir_open(struct inode *node, struct file *filp)
{
	return 0;
}

static int pp_ir_close(struct inode *node, struct file *filp)
{
	return 0;
}

static ssize_t pp_ir_write(struct file *file, const char __user *buf,
			   size_t size, loff_t *off)
{
	u8 data[51], tx[55], rx_buf[55];
	u8 type = pp_ir_type(file);
	int ret;

	if (size >= 21)
		return -EINVAL;
	if (size && pp_copy_from_user(data, buf, size) < 0)
		return -EFAULT;
	protocol_default_init(tx, data, size, type, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, size + 5);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return ret;
	if (ret != 6)
		return -EIO;
	ret = anaysis_reply_data(rx_buf, 6, tx[0], tx[size + 4], tx[2]);
	if (ret == -EINVAL)
		return -EINVAL;
	if (ret != 0)
		return -EIO;
	return size;
}

static ssize_t pp_ir_read(struct file *file, char __user *buf,
			  size_t size, loff_t *off)
{
	u8 data[2], tx[20], rx_buf[20];
	u8 type = pp_ir_type(file);
	size_t rx_len;
	int ret;

	if (size > 8)
		return -EINVAL;
	if (size == 0)
		return 0;
	data[0] = size;
	rx_len = size + 5;
	protocol_default_init(tx, data, 1, type, 3, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 6);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, rx_len);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return ret;
	if (ret != rx_len)
		return -EIO;
	if (anaysis_reply_data(rx_buf, rx_len, tx[0], tx[5], tx[2]) == -EINVAL)
		memset(rx_buf, 0, rx_len);
	else if (anaysis_reply_data(rx_buf, rx_len, tx[0], tx[5], tx[2]) != 0)
		return -EIO;
	if (copy_to_user(buf, rx_buf + 3, size))
		return -EFAULT;
	return size;
}

static long pp_ir_ioctl(struct file *file, unsigned int cmd,
			unsigned long arg)
{
	u8 mydata[10], tx[55], rx_buf[55];
	u8 type = pp_ir_type(file);
	size_t rx_len;
	int ret;

	if (cmd == 0x400a410a) {
		if (copy_from_user(mydata, (void __user *)arg, 10))
			return -EFAULT;
		protocol_default_init(tx, mydata, 10, type, 7, get_random_u8());
		mutex_lock(&uart_mutex);
		ret = pinpong_control_uart_write((char *)tx, 15);
		if (ret >= 0)
			ret = pinpong_control_uart_read((char *)rx_buf, 6);
		mutex_unlock(&uart_mutex);
		if (ret < 0)
			return ret;
		if (ret != 6)
			return -EIO;
		if (anaysis_reply_data(rx_buf, 6, tx[0], tx[14], tx[2]) != 0)
			return -EIO;
		return 0;
	}
	if (cmd != 0xc00a410b)
		return -ENOTTY;
	if (copy_from_user(mydata, (void __user *)arg, 10))
		return -EFAULT;
	rx_len = mydata[0] > 46 ? 9 : 6;
	protocol_default_init(tx, mydata, 10, type, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 15);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, rx_len);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return ret;
	if (ret != rx_len)
		return -EIO;
	if (anaysis_reply_data(rx_buf, rx_len, tx[0], tx[14], tx[2]) != 0)
		return -EIO;
	mydata[0] = rx_buf[3];
	mydata[1] = rx_buf[4];
	mydata[2] = rx_buf[5];
	mydata[3] = rx_buf[6];
	mydata[4] = rx_buf[7];
	if (rx_len >= 9) {
		mydata[5] = rx_buf[8];
		mydata[6] = rx_buf[9];
		mydata[7] = rx_buf[10];
		mydata[8] = rx_buf[11];
		mydata[9] = rx_buf[12];
	}
	if (copy_to_user((void __user *)arg, mydata, 10))
		return -EFAULT;
	return 0;
}

static const struct file_operations pp_ir_fops = {
	.owner = THIS_MODULE,
	.open = pp_ir_open,
	.release = pp_ir_close,
	.read = pp_ir_read,
	.write = pp_ir_write,
	.unlocked_ioctl = pp_ir_ioctl,
};

int pinpong_linux_ir_init(void)
{
	int ret = alloc_chrdev_region(&pp_ir_chr.dev, 0, 2, "pinpong_ir");

	if (ret)
		return ret;
	cdev_init(&pp_ir_chr.cdev, &pp_ir_fops);
	pp_ir_chr.cdev.owner = THIS_MODULE;
	ret = cdev_add(&pp_ir_chr.cdev, pp_ir_chr.dev, 2);
	if (ret)
		goto err_region;
	pp_ir_chr.cls = class_create("pinpong_ir_class");
	if (IS_ERR(pp_ir_chr.cls)) {
		ret = PTR_ERR(pp_ir_chr.cls);
		goto err_cdev;
	}
	if (IS_ERR(device_create(pp_ir_chr.cls, NULL, pp_ir_chr.dev, NULL,
				 "ir_send"))) {
		ret = -ENODEV;
		goto err_class;
	}
	if (IS_ERR(device_create(pp_ir_chr.cls, NULL, pp_ir_chr.dev + 1, NULL,
				 "ir_recv"))) {
		device_destroy(pp_ir_chr.cls, pp_ir_chr.dev);
		ret = -ENODEV;
		goto err_class;
	}
	pp_ir_chr.count = 2;
	pp_ir_chr.devname = "ir_send";
	pp_ir_chr.fops = &pp_ir_fops;
	return 0;
err_class:
	class_destroy(pp_ir_chr.cls);
err_cdev:
	cdev_del(&pp_ir_chr.cdev);
err_region:
	unregister_chrdev_region(pp_ir_chr.dev, 2);
	return ret;
}

void pinpong_linux_ir_exit(void)
{
	device_destroy(pp_ir_chr.cls, pp_ir_chr.dev);
	device_destroy(pp_ir_chr.cls, pp_ir_chr.dev + 1);
	class_destroy(pp_ir_chr.cls);
	cdev_del(&pp_ir_chr.cdev);
	unregister_chrdev_region(pp_ir_chr.dev, 2);
}

// SPDX-License-Identifier: GPL-2.0
/*
 * Core of the UNIHIKER pinpong module: /dev/ttyS3 bridge, pinpong_config,
 * pinpong_count and module lifecycle.  Reconstructed from the vendor 6.1
 * module and adapted to mainline Linux 7.4.
 */

#include "pinpong.h"
#include <linux/version.h>

long dev_iic1 = 1;
long dev_spi0 = 1;
long dev_spi1 = 1;
long dev_uart = 1;
long dev_pwm = 1;
long dev_gpio = 1;
long dev_adc = 1;
long dev_ws2812 = 1;
long dev_buzz = 1;
long dev_dht = 1;
long dev_imu20689 = 1;
long dev_18b20 = 1;
long dev_sr04 = 1;
long dev_ir_send = 1;
long dev_ir_recv = 1;
long dev_config = 1;

module_param(dev_iic1, long, 0644);
module_param(dev_spi0, long, 0644);
module_param(dev_spi1, long, 0644);
module_param(dev_uart, long, 0644);
module_param(dev_pwm, long, 0644);
module_param(dev_gpio, long, 0644);
module_param(dev_adc, long, 0644);
module_param(dev_ws2812, long, 0644);
module_param(dev_buzz, long, 0644);
module_param(dev_dht, long, 0644);
module_param(dev_imu20689, long, 0644);
module_param(dev_18b20, long, 0644);
module_param(dev_sr04, long, 0644);
module_param(dev_ir_send, long, 0644);
module_param(dev_ir_recv, long, 0644);

DEFINE_MUTEX(uart_mutex);
EXPORT_SYMBOL_GPL(uart_mutex);
int uart_flag;
EXPORT_SYMBOL_GPL(uart_flag);
u8 gpio_state[48];

/* ---------------- /dev/ttyS3 bridge ---------------- */
static DEFINE_MUTEX(uart_io_lock);
static struct file *pinpong_uart_filp;

static void pinpong_uart_open(void)
{
	struct file *f;
	struct tty_file_private *priv;
	struct tty_struct *tty;
	struct ktermios term;

	mutex_lock(&uart_io_lock);
	if (pinpong_uart_filp && !IS_ERR(pinpong_uart_filp))
		goto out;

	f = filp_open("/dev/ttyS3", O_RDWR | O_NONBLOCK | O_NOCTTY, 0);
	if (IS_ERR(f)) {
		pinpong_uart_filp = NULL;
		goto out;
	}
	pinpong_uart_filp = f;
	priv = f->private_data;
	if (!priv || !priv->tty)
		goto out;
	tty = priv->tty;
	down_read(&tty->termios_rwsem);
	term = tty->termios;
	up_read(&tty->termios_rwsem);
	tty_termios_encode_baud_rate(&term, 4000000, 4000000);
	term.c_cflag &= ~(CSIZE | PARENB | PARODD | CSTOPB | CRTSCTS | HUPCL);
	term.c_cflag |= CS8 | CREAD | CLOCAL;
	term.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR |
			  ICRNL | IXON | IXOFF | IXANY);
	term.c_oflag &= ~OPOST;
	term.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
	tty_set_termios(tty, &term);
out:
	mutex_unlock(&uart_io_lock);
}

void pinpong_control_uart_exit(void)
{
	mutex_lock(&uart_io_lock);
	if (pinpong_uart_filp && !IS_ERR(pinpong_uart_filp))
		filp_close(pinpong_uart_filp, NULL);
	pinpong_uart_filp = NULL;
	mutex_unlock(&uart_io_lock);
}

int pinpong_control_uart_init(void)
{
	pinpong_uart_open();
	return 0;
}

static void uart_flush_rx_now(struct file *f)
{
	loff_t pos = 0;
	u8 buf[256];

	if (!f || IS_ERR(f))
		return;
	while (kernel_read(f, buf, sizeof(buf), &pos) > 0)
		;
}

int pinpong_control_uart_read(char *buf, size_t len)
{
	size_t got = 0;
	ktime_t t_start, dl_total, dl_gap;

	if (!pinpong_uart_filp || IS_ERR(pinpong_uart_filp))
		return -ENODEV;
	if (!buf || !len)
		return -EINVAL;

	t_start = ktime_get();
	dl_gap = t_start + 20 * NSEC_PER_MSEC;
	dl_total = t_start + 200 * NSEC_PER_MSEC;
	while (got < len) {
		ssize_t n = kernel_read(pinpong_uart_filp, buf + got, len - got, NULL);

		if (n > 0) {
			got += n;
			dl_gap = ktime_get() + 20 * NSEC_PER_MSEC;
			continue;
		}
		if (n < 0 && n != -EAGAIN && n != -EWOULDBLOCK)
			return n;
		if (ktime_get() > dl_total)
			break;
		if (ktime_get() > dl_gap)
			break;
		usleep_range(120, 240);
	}
	return got;
}

ssize_t pinpong_control_uart_write(char *buf, size_t len)
{
	size_t left = len;
	char *p = buf;
	ktime_t deadline;

	if (!pinpong_uart_filp || IS_ERR(pinpong_uart_filp))
		return -ENODEV;
	if (!buf || !len)
		return -EINVAL;

	uart_flush_rx_now(pinpong_uart_filp);
	deadline = ktime_get() + 1 * NSEC_PER_MSEC;
	while (left) {
		ssize_t n = kernel_write(pinpong_uart_filp, p, left, NULL);

		if (n > 0) {
			p += n;
			left -= n;
			continue;
		}
		if (n == -EAGAIN || n == -ERESTARTSYS) {
			if (ktime_get() > deadline) {
				if (left == len)
					return -EAGAIN;
				return len - left;
			}
			udelay(100);
			yield();
			continue;
		}
		if (n == 0) {
			if (left == len)
				return -EAGAIN;
			return len - left;
		}
		if (left == len)
			return n;
		return len - left;
	}
	return len;
}

/* Generic protocol transaction used by the peripheral drivers. */
int pp_exchange(u8 type, u8 cmd, const u8 *payload, u8 plen,
		u8 *rx, u8 rxlen)
{
	u8 tx[64];
	u8 txlen = plen + 5;
	ssize_t w;
	int r, ret = 0;
	u8 num = get_random_u8();

	if (txlen > sizeof(tx) || !rx)
		return -EINVAL;
	protocol_default_init(tx, (u8 *)payload, plen, type, cmd, num);
	mutex_lock(&uart_mutex);
	w = pinpong_control_uart_write((char *)tx, txlen);
	if (w < 0) {
		ret = (int)w;
		goto unlock;
	}
	if (w != txlen) {
		ret = -EIO;
		goto unlock;
	}
	r = pinpong_control_uart_read((char *)rx, rxlen);
	if (r < 0) {
		ret = r;
		goto unlock;
	}
	if (r != rxlen) {
		ret = -EIO;
		goto unlock;
	}
	if (anaysis_reply_data(rx, rxlen, tx[0], tx[txlen - 1], tx[2]) != 0)
		ret = -EBADMSG;
unlock:
	mutex_unlock(&uart_mutex);
	return ret;
}
EXPORT_SYMBOL_GPL(pp_exchange);

/* ---------------- gd32v reset ---------------- */
void gd32v_reset(void)
{
	u8 data[1] = { 0x1f };
	u8 tx[16];
	u8 num = get_random_u8();

	protocol_default_init(tx, data, 1, 10, 7, num);
	mutex_lock(&uart_mutex);
	pinpong_control_uart_write((char *)tx, 6);
	mutex_unlock(&uart_mutex);
}
EXPORT_SYMBOL_GPL(gd32v_reset);

/* ---------------- pinpong_config ---------------- */
struct ioData {
	u8 data[2];
};

struct ioData_conflict {
	u8 data[4];
};

static struct class *pp_config_class;
static int pp_config_major;
static struct task_struct *pp_uart_thread;

static ssize_t pp_config_read(struct file *file, char __user *buf,
			      size_t size, loff_t *off)
{
	u8 data[1], tx[16], rx_buf[100] = {0};
	u8 rx_len;
	int ret;

	if (size < 1 || size > 48)
		return -EINVAL;
	rx_len = size + 6;
	data[0] = size + 1;
	protocol_default_init(tx, data, 1, 10, 3, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 6);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, rx_len);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != rx_len)
		return -EIO;
	if (anaysis_reply_data(rx_buf, rx_len, tx[0], tx[5], tx[2]) < 0)
		return -EFAULT;
	if (rx_buf[51] == 0xff) {
		if (copy_to_user(buf, gpio_state, size))
			return -EFAULT;
	} else {
		if (copy_to_user(buf, rx_buf + 3, size))
			return -EFAULT;
		memcpy(gpio_state, rx_buf + 3, size);
	}
	return size;
}

static ssize_t pp_config_write(struct file *file, const char __user *buf,
			       size_t size, loff_t *off)
{
	u8 data[50], tx[55], rx_buf[55];
	u8 tx_len;
	int ret;

	if (size < 1 || size > 49)
		return -EINVAL;
	if (copy_from_user(data, buf, size))
		return -EFAULT;
	protocol_default_init(tx, data, size, 10, 2, get_random_u8());
	tx_len = size + 5;
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, tx_len);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[tx_len - 1], tx[2]) != 0)
		return -EFAULT;
	memcpy(gpio_state + data[0], data + 1, size - 1);
	return size;
}

static int pp_set_all_gpio_mode(void)
{
	u8 data[49], tx[255], rx_buf[50];
	int ret;

	data[0] = 0;
	memcpy(data + 1, gpio_state, 48);
	protocol_default_init(tx, data, 49, 10, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 54);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx_buf, 6, tx[0], tx[53], tx[2]) != 0)
		return -EIO;
	return 0;
}

static long pp_config_ioctl(struct file *file, unsigned int cmd,
			    unsigned long args)
{
	u8 data[1], tx[55], rx_buf[55];
	int ret;
	struct ioData mydata;
	u8 mode;

	switch (cmd) {
	case 0x5201:
		if (copy_from_user(&mydata, (void __user *)args, 2))
			return -EFAULT;
		data[0] = 0x1e;
		protocol_default_init(tx, data, 1, 10, 7, get_random_u8());
		mutex_lock(&uart_mutex);
		ret = pinpong_control_uart_write((char *)tx, 6);
		if (ret >= 0)
			ret = pinpong_control_uart_read((char *)rx_buf, 7);
		mutex_unlock(&uart_mutex);
		if (ret < 0 || ret != 7)
			return -EIO;
		if (anaysis_reply_data(rx_buf, 7, tx[0], tx[5], tx[2]) != 0)
			return -EFAULT;
		mydata.data[0] = rx_buf[3];
		mydata.data[1] = rx_buf[4];
		if (copy_to_user((void __user *)args, &mydata, 2))
			return -EFAULT;
		return 0;
	case 0x6301:
		if (copy_from_user(&mode, (void __user *)args, 1))
			return -EFAULT;
		gd32v_reset();
		return 0;
	case 0x430a:
		return pp_set_all_gpio_mode();
	case 0x4102:
		if (dev_spi0 == 0) {
			dev_spi0 = 1;
			pinpong_linux_spi0_init();
		}
		if (dev_spi1 == 0) {
			dev_spi1 = 1;
			pinpong_linux_spi1_init();
		}
		if (dev_uart == 0) {
			dev_uart = 1;
			pinpong_linux_serial_init();
		}
		if (dev_iic1 == 0) {
			dev_iic1 = 1;
			pinpong_linux_i2c1_init();
		}
		if (dev_pwm == 0) {
			dev_pwm = 1;
			pinpong_linux_pwm_init();
		}
		if (dev_gpio == 0) {
			dev_gpio = 1;
			pinpong_linux_gpio_init();
		}
		if (dev_ws2812 == 0) {
			dev_ws2812 = 1;
			pinpong_linux_2812_init();
		}
		if (dev_dht == 0) {
			dev_dht = 1;
			pinpong_linux_dht_init();
		}
		if (dev_18b20 == 0) {
			dev_18b20 = 1;
			pinpong_linux_ds18b20_init();
		}
		return 0;
	default:
		return -EINVAL;
	}
}

static int pp_config_open(struct inode *node, struct file *file)
{
	return 0;
}

static int pp_config_close(struct inode *node, struct file *file)
{
	return 0;
}

static const struct file_operations pp_config_fops = {
	.owner = THIS_MODULE,
	.open = pp_config_open,
	.release = pp_config_close,
	.read = pp_config_read,
	.write = pp_config_write,
	.unlocked_ioctl = pp_config_ioctl,
};

static void pp_dev_release(struct device *dev) { }

static int pp_config_probe(struct platform_device *pdev)
{
	int ret;
	dev_t dev;

	pp_config_major = register_chrdev(0, "config", &pp_config_fops);
	if (pp_config_major < 0)
		return pp_config_major;
	pp_config_class = class_create("config_class");
	if (IS_ERR(pp_config_class)) {
		ret = PTR_ERR(pp_config_class);
		unregister_chrdev(pp_config_major, "config");
		return ret;
	}
	dev = MKDEV(pp_config_major, 0);
	if (IS_ERR(device_create(pp_config_class, NULL, dev, NULL,
				 "pinpong_config"))) {
		class_destroy(pp_config_class);
		unregister_chrdev(pp_config_major, "config");
		return -ENODEV;
	}
	return 0;
}

static void pp_config_remove(struct platform_device *pdev)
{
	device_destroy(pp_config_class, MKDEV(pp_config_major, 0));
	class_destroy(pp_config_class);
	unregister_chrdev(pp_config_major, "config");
}

static struct platform_device pp_config_pdev = {
	.name = "pinpong_config",
	.id = -1,
	.dev.release = pp_dev_release,
};

static struct platform_driver pp_config_pdrv = {
	.probe = pp_config_probe,
	.remove = pp_config_remove,
	.driver.name = "pinpong_config",
};

static int read_uart_data(int total_len)
{
	u8 payload[1], tx[16], rx_buf[256];
	int remain = total_len;

	while (remain > 0) {
		int this_len = remain > 240 ? 240 : remain;
		u8 rx_len = this_len + 6;
		ssize_t w;
		int r;

		payload[0] = this_len + 1;
		protocol_default_init(tx, payload, 1, 3, 3, get_random_u8());
		mutex_lock(&uart_mutex);
		w = pinpong_control_uart_write((char *)tx, 6);
		if (w < 0) {
			mutex_unlock(&uart_mutex);
			return -EIO;
		}
		r = pinpong_control_uart_read((char *)rx_buf, rx_len);
		mutex_unlock(&uart_mutex);
		if (r < 0 || r != rx_len)
			return -EIO;
		if (anaysis_reply_data(rx_buf, rx_len, tx[0], tx[5], tx[2]) != 0)
			return -EIO;
		if (rx_buf[3] != this_len)
			return -71;
		pp_uart_recv(rx_buf + 4, rx_buf[3]);
		remain -= rx_buf[3];
	}
	return 0;
}

static int pp_uart_thread_fn(void *data)
{
	u8 payload[1], tx[16], rx_buf[16];
	int r;

	while (!kthread_should_stop()) {
		if (!uart_flag) {
			msleep_interruptible(50);
			continue;
		}
		payload[0] = 0x11;
		protocol_default_init(tx, payload, 1, 3, 7, get_random_u8());
		mutex_lock(&uart_mutex);
		r = pinpong_control_uart_write((char *)tx, 6);
		if (r >= 0)
			r = pinpong_control_uart_read((char *)rx_buf, 6);
		mutex_unlock(&uart_mutex);
		if (r != 6)
			msleep_interruptible(20);
		else if (rx_buf[3] == 0)
			msleep_interruptible(50);
		else if (read_uart_data(rx_buf[3]) < 0)
			msleep_interruptible(10);
	}
	return 0;
}

int pinpong_config_init(void)
{
	int ret = platform_device_register(&pp_config_pdev);

	if (ret)
		return ret;
	ret = platform_driver_register(&pp_config_pdrv);
	if (ret) {
		platform_device_unregister(&pp_config_pdev);
		return ret;
	}
	pp_uart_thread = kthread_run(pp_uart_thread_fn, NULL, "pp_uart_rx");
	if (IS_ERR(pp_uart_thread)) {
		ret = PTR_ERR(pp_uart_thread);
		pp_uart_thread = NULL;
		platform_driver_unregister(&pp_config_pdrv);
		platform_device_unregister(&pp_config_pdev);
		return ret;
	}
	return 0;
}

void pinpong_config_exit(void)
{
	if (pp_uart_thread) {
		kthread_stop(pp_uart_thread);
		pp_uart_thread = NULL;
	}
	platform_driver_unregister(&pp_config_pdrv);
	platform_device_unregister(&pp_config_pdev);
}

/* ---------------- pinpong_count ---------------- */
static struct work_struct pinpong_reset_work;
static int pp_count_major;
static struct class *pp_count_class;
static int _pinpong_count;
static u32 _pinpong_userFlag;

static void pinpong_reset_work_func(struct work_struct *work)
{
	gd32v_reset();
}

static ssize_t pp_count_read(struct file *file, char __user *buf,
			     size_t size, loff_t *off)
{
	if (size != 4 || !buf)
		return -EINVAL;
	if (copy_to_user(buf, &_pinpong_userFlag, 4))
		return -EFAULT;
	return 4;
}

static ssize_t pp_count_write(struct file *file, const char __user *buf,
			      size_t size, loff_t *off)
{
	if (!buf)
		return -EINVAL;
	if (size >= 5)
		return -EINVAL;
	if (copy_from_user(&_pinpong_userFlag, buf, size))
		return -EFAULT;
	return size;
}

static int pp_count_open(struct inode *node, struct file *file)
{
	_pinpong_count++;
	return 0;
}

static int pp_count_close(struct inode *node, struct file *file)
{
	if (_pinpong_count > 0)
		_pinpong_count--;
	if (_pinpong_count == 0)
		schedule_work(&pinpong_reset_work);
	return 0;
}

static const struct file_operations pp_count_fops = {
	.owner = THIS_MODULE,
	.open = pp_count_open,
	.release = pp_count_close,
	.read = pp_count_read,
	.write = pp_count_write,
};

static int pp_count_probe(struct platform_device *pdev)
{
	int ret;
	dev_t dev;

	pp_count_major = register_chrdev(0, "count", &pp_count_fops);
	if (pp_count_major < 0)
		return pp_count_major;
	pp_count_class = class_create("count_class");
	if (IS_ERR(pp_count_class)) {
		ret = PTR_ERR(pp_count_class);
		unregister_chrdev(pp_count_major, "count");
		return ret;
	}
	dev = MKDEV(pp_count_major, 0);
	if (IS_ERR(device_create(pp_count_class, NULL, dev, NULL,
				 "pinpong_count"))) {
		class_destroy(pp_count_class);
		unregister_chrdev(pp_count_major, "count");
		return -ENODEV;
	}
	return 0;
}

static void pp_count_remove(struct platform_device *pdev)
{
	device_destroy(pp_count_class, MKDEV(pp_count_major, 0));
	class_destroy(pp_count_class);
	unregister_chrdev(pp_count_major, "count");
}

static struct platform_device pp_count_pdev = {
	.name = "pinpong_count",
	.id = -1,
	.dev.release = pp_dev_release,
};

static struct platform_driver pp_count_pdrv = {
	.probe = pp_count_probe,
	.remove = pp_count_remove,
	.driver.name = "pinpong_count",
};

int pinpong_linux_count_init(void)
{
	int ret;

	INIT_WORK(&pinpong_reset_work, pinpong_reset_work_func);
	ret = platform_device_register(&pp_count_pdev);
	if (!ret)
		ret = platform_driver_register(&pp_count_pdrv);
	if (ret)
		platform_device_unregister(&pp_count_pdev);
	return ret;
}

void pinpong_linux_count_exit(void)
{
	platform_driver_unregister(&pp_count_pdrv);
	platform_device_unregister(&pp_count_pdev);
}

/* ---------------- module init/exit ---------------- */
static void init_gpio_mode(void)
{
	int i;

	for (i = 0; i < 48; i++) {
		u8 v = 0;

		if (i >= 32 && i <= 44)
			gpio_state[i] = 0;
		if (dev_gpio & (1UL << i))
			v = 0x01;
		else if (dev_iic1 & (1UL << i))
			v = 0x02;
		else if ((dev_spi0 | dev_spi1) & (1UL << i))
			v = 0x04;
		else if (dev_uart & (1UL << i))
			v = 0x08;
		else if (dev_pwm & (1UL << i))
			v = 0x10;
		else if (dev_adc & (1UL << i))
			v = 0x20;
		else if (dev_ws2812 & (1UL << i))
			v = 'A';
		else if (dev_buzz & (1UL << i))
			v = 'D';
		else if (dev_dht & (1UL << i))
			v = 'B';
		else if (dev_18b20 & (1UL << i))
			v = 'C';
		else if (dev_sr04 & (1UL << i))
			v = 'E';
		else if (dev_ir_send & (1UL << i))
			v = 'F';
		else if (dev_ir_recv & (1UL << i))
			v = 'G';
		if (!(i >= 32 && i <= 44))
			gpio_state[i] = v;
	}
}

static int __init pinpong_linux_fw_init(void)
{
	init_gpio_mode();
	pinpong_control_uart_init();
	if (dev_iic1)
		pinpong_linux_i2c1_init();
	if (dev_uart)
		pinpong_linux_serial_init();
	if (dev_spi0)
		pinpong_linux_spi0_init();
	if (dev_spi1)
		pinpong_linux_spi1_init();
	if (dev_pwm)
		pinpong_linux_pwm_init();
	if (dev_gpio)
		pinpong_linux_gpio_init();
	pinpong_linux_adc_init();
	if (dev_config)
		pinpong_config_init();
	if (dev_ws2812)
		pinpong_linux_2812_init();
	if (dev_dht)
		pinpong_linux_dht_init();
	if (dev_18b20)
		pinpong_linux_ds18b20_init();
	pinpong_linux_buzzer_init();
	pinpong_linux_icm20689_init();
	pinpong_linux_sr04_init();
	pinpong_linux_gp2y_init();
	pinpong_linux_ir_init();
	pinpong_linux_count_init();
	return 0;
}

static void __exit pinpong_linux_fw_exit(void)
{
	if (dev_iic1)
		pinpong_linux_i2c1_exit();
	if (dev_spi0)
		pinpong_linux_spi0_exit();
	if (dev_spi1)
		pinpong_linux_spi1_exit();
	if (dev_pwm)
		pinpong_linux_pwm_exit();
	if (dev_gpio)
		pinpong_linux_gpio_exit();
	pinpong_linux_adc_exit();
	if (dev_config)
		pinpong_config_exit();
	if (dev_uart)
		pinpong_linux_serial_exit();
	if (dev_ws2812)
		pinpong_linux_2812_exit();
	if (dev_dht)
		pinpong_linux_dht_exit();
	if (dev_18b20)
		pinpong_linux_ds18b20_exit();
	pinpong_linux_buzzer_exit();
	pinpong_linux_icm20689_exit();
	pinpong_linux_sr04_exit();
	pinpong_linux_gp2y_exit();
	pinpong_linux_ir_exit();
	pinpong_linux_count_exit();
	pinpong_control_uart_exit();
}

module_init(pinpong_linux_fw_init);
module_exit(pinpong_linux_fw_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("liuzhixin");
MODULE_DESCRIPTION("Pinpong Linux Platform Device Drivers (mainline 7.4 port)");
MODULE_VERSION("1.0.0");

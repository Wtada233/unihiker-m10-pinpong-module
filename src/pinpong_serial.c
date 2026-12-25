// SPDX-License-Identifier: GPL-2.0
/*
 * Virtual tty /dev/ttySP0 and PTY-loopback helpers, carrying UART traffic
 * between user space and the GD32 firmware.  Reconstructed from the vendor
 * module and adapted to mainline Linux 7.4.
 */

#include "pinpong.h"

struct pinpong_tty_port_platform_config {
	int port_index;
};

struct pinpong_tty_port {
	struct tty_port port;
	unsigned int index;
	bool loopback_flag;
	struct work_struct work;
	struct kfifo xmit_fifo;
	spinlock_t write_lock;
	struct device *tty_dev;
};

static struct pinpong_tty_port *pinpong_tty_port_table[6];
static struct pinpong_tty_port *pinpont_port;
static struct tty_driver *pinpong_tty_driver;

static void pinpong_tty_port_dev_release(struct device *dev) { }

static struct pinpong_tty_port *pinpong_tty_port_get(unsigned int index)
{
	if (index >= 6)
		return NULL;
	return pinpong_tty_port_table[index];
}

static void pinpong_tty_port_remove(struct pinpong_tty_port *port)
{
	if (port && port->index < 6 &&
	    pinpong_tty_port_table[port->index] == port) {
		pinpong_tty_port_table[port->index] = NULL;
		tty_port_put(&port->port);
	}
}

static void uart_recv(u8 *buf, u8 len)
{
	if (!buf || !len)
		return;
	if (pinpont_port) {
		tty_insert_flip_string_fixed_flag(&pinpont_port->port, buf,
						  TTY_NORMAL, len);
		tty_flip_buffer_push(&pinpont_port->port);
	}
}

void pp_uart_recv(u8 *buf, u8 len)
{
	uart_recv(buf, len);
}

static void pinpong_tty_flush_to_port(struct work_struct *workp)
{
	struct pinpong_tty_port *pp =
		container_of(workp, struct pinpong_tty_port, work);
	struct tty_struct *tty;
	unsigned char buff[1024];
	unsigned long flags;
	int len;

	tty = tty_port_tty_get(&pp->port);
	spin_lock_irqsave(&pp->write_lock, flags);
	len = kfifo_out(&pp->xmit_fifo, buff, sizeof(buff));
	spin_unlock_irqrestore(&pp->write_lock, flags);
	if (pp->loopback_flag && len > 0) {
		tty_insert_flip_string_fixed_flag(&pp->port, buff, TTY_NORMAL,
						  len);
		tty_flip_buffer_push(&pp->port);
	}
	if (kfifo_avail(&pp->xmit_fifo) > 256 && tty)
		tty_wakeup(tty);
	if (tty)
		tty_kref_put(tty);
}

static int pinpong_tty_install(struct tty_driver *driver,
			       struct tty_struct *tty)
{
	struct pinpong_tty_port *port;
	int ret;

	if (tty->index >= 6)
		return -ENXIO;
	port = pinpong_tty_port_get(tty->index);
	if (!port)
		return -ENXIO;
	if (!tty_port_get(&port->port))
		return -ENODEV;
	ret = tty_standard_install(driver, tty);
	if (ret == 0) {
		tty->driver_data = port;
		uart_flag = 1;
	} else {
		tty_port_put(&port->port);
	}
	return ret;
}

static void pinpong_tty_remove(struct tty_driver *driver,
			       struct tty_struct *tty)
{
	struct pinpong_tty_port *port = tty->driver_data;

	if (port && port->index < 6)
		pinpong_tty_port_table[port->index] = NULL;
}

static void pinpong_tty_cleanup(struct tty_struct *tty)
{
	struct pinpong_tty_port *port = tty->driver_data;

	tty->driver_data = NULL;
	if (port)
		tty_port_put(&port->port);
}

static int pinpong_tty_controller_open(struct tty_struct *tty,
				       struct file *filp)
{
	struct pinpong_tty_port *port = tty->driver_data;

	if (!port)
		return -ENODEV;
	return tty_port_open(&port->port, tty, filp);
}

static void pinpong_tty_controller_close(struct tty_struct *tty,
					 struct file *filp)
{
	struct pinpong_tty_port *port = tty->driver_data;

	if (!port)
		return;
	flush_work(&port->work);
	tty_port_close(&port->port, tty, filp);
}

static void pinpong_tty_controller_hangup(struct tty_struct *tty)
{
	struct pinpong_tty_port *port = tty->driver_data;

	if (!port)
		return;
	tty_port_hangup(&port->port);
}

static ssize_t pinpong_tty_controller_write(struct tty_struct *tty,
					    const u8 *buf, size_t count)
{
	u8 tx_buf[255], rx_buf[255];
	u8 n, type_num;
	int ret;

	if (!buf || !count)
		return 0;
	if (count > 250)
		count = 250;
	type_num = get_random_u8();
	protocol_default_init(tx_buf, (u8 *)buf, count, 3, 2, type_num);
	n = count + 5;
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx_buf, n);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, 6);
	mutex_unlock(&uart_mutex);
	if (ret == 6)
		anaysis_reply_data(rx_buf, 6, tx_buf[0], tx_buf[n - 1],
				   tx_buf[2]);
	return count;
}

static unsigned int pinpong_tty_write_room(struct tty_struct *tty)
{
	struct pinpong_tty_port *port = tty->driver_data;

	if (!port)
		return 0;
	return kfifo_avail(&port->xmit_fifo);
}

static void pinpong_tty_set_termios(struct tty_struct *tty,
				    const struct ktermios *old)
{
	u8 data[6], tx_buf[255], rx_buf[255];
	unsigned int cflag, baud;
	u8 code;

	baud = tty_termios_baud_rate(&tty->termios);
	if (baud <= 9600)
		code = 1;
	else if (baud < 19201)
		code = 2;
	else if (baud < 38401)
		code = 3;
	else if (baud < 57601)
		code = 4;
	else if (baud < 115201)
		code = 5;
	else if (baud < 230401)
		code = 6;
	else if (baud < 460801)
		code = 7;
	else if (baud < 921601)
		code = 8;
	else
		code = 1;
	cflag = tty->termios.c_cflag;
	data[0] = 0x10;
	data[1] = code;
	data[2] = 8;
	data[3] = (cflag & PARENB) ? ((cflag & PARODD) ? 2 : 1) : 0;
	data[4] = (cflag & CSTOPB) ? 2 : 1;
	data[5] = 1;
	protocol_default_init(tx_buf, data, 6, 3, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	pinpong_control_uart_write((char *)tx_buf, 11);
	if (pinpong_control_uart_read((char *)rx_buf, 6) == 6)
		anaysis_reply_data(rx_buf, 6, tx_buf[0], tx_buf[10],
				   tx_buf[2]);
	mutex_unlock(&uart_mutex);
}

static int pinpong_tty_tiocmget(struct tty_struct *tty)
{
	return 0;
}

static int pinpong_tty_tiocmset(struct tty_struct *tty, unsigned int set,
				unsigned int clear)
{
	return 0;
}

static int pinpong_tty_port_activate(struct tty_port *tport,
				     struct tty_struct *tty)
{
	struct pinpong_tty_port *port = tty->driver_data;

	if (port)
		port->loopback_flag = true;
	return 0;
}

static void pinpong_tty_port_shutdown(struct tty_port *port)
{
	struct pinpong_tty_port *pp =
		container_of(port, struct pinpong_tty_port, port);

	pp->loopback_flag = false;
}

static void pinpong_tty_port_destruct(struct tty_port *port)
{
	struct pinpong_tty_port *pp =
		container_of(port, struct pinpong_tty_port, port);

	if (!pp)
		return;
	flush_work(&pp->work);
	kfifo_free(&pp->xmit_fifo);
	kfree(pp);
}

static const struct tty_port_operations pinpong_tty_port_ops = {
	.shutdown = pinpong_tty_port_shutdown,
	.activate = pinpong_tty_port_activate,
	.destruct = pinpong_tty_port_destruct,
};

static const struct tty_operations pinpong_tty_ops = {
	.install = pinpong_tty_install,
	.remove = pinpong_tty_remove,
	.open = pinpong_tty_controller_open,
	.close = pinpong_tty_controller_close,
	.cleanup = pinpong_tty_cleanup,
	.write = pinpong_tty_controller_write,
	.write_room = pinpong_tty_write_room,
	.set_termios = pinpong_tty_set_termios,
	.hangup = pinpong_tty_controller_hangup,
	.tiocmget = pinpong_tty_tiocmget,
	.tiocmset = pinpong_tty_tiocmset,
};

static ssize_t vtty_receive_buff_store(struct device *dev,
				       struct device_attribute *attr,
				       const char *buf, size_t count)
{
	struct pinpong_tty_port *port = dev_get_drvdata(dev);
	struct tty_struct *tty;

	if (!count || !port)
		return -EINVAL;
	tty = tty_port_tty_get(&port->port);
	if (!tty)
		return -EINVAL;
	tty_insert_flip_string_fixed_flag(&port->port, (const u8 *)buf,
					  TTY_NORMAL, count);
	tty_flip_buffer_push(&port->port);
	tty_kref_put(tty);
	return count;
}

static ssize_t vtty_loopback_show(struct device *dev,
				  struct device_attribute *attr, char *buf)
{
	struct pinpong_tty_port *port = dev_get_drvdata(dev);

	if (!port)
		return -EINVAL;
	return sprintf(buf, "%d\n", port->loopback_flag ? 1 : 0);
}

static ssize_t vtty_loopback_store(struct device *dev,
				   struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct pinpong_tty_port *port = dev_get_drvdata(dev);
	unsigned long long v;

	if (!port || kstrtoull(buf, 10, &v))
		return -EINVAL;
	port->loopback_flag = v != 0;
	return count;
}

static DEVICE_ATTR(vtty_loopback, 0644, vtty_loopback_show,
		   vtty_loopback_store);
static DEVICE_ATTR(vtty_receive_buff, 0200, NULL, vtty_receive_buff_store);

static struct attribute *pinpong_tty_attrs[] = {
	&dev_attr_vtty_loopback.attr,
	&dev_attr_vtty_receive_buff.attr,
	NULL,
};

static const struct attribute_group pinpong_tty_attr_group = {
	.attrs = pinpong_tty_attrs,
};

static int pinpong_tty_port_platform_probe(struct platform_device *pdev)
{
	struct pinpong_tty_port_platform_config *cfg =
		dev_get_platdata(&pdev->dev);
	struct pinpong_tty_port *pp;
	unsigned int index = cfg ? cfg->port_index : 0;
	int ret;

	pp = kzalloc(sizeof(*pp), GFP_KERNEL);
	if (!pp)
		return -ENOMEM;
	tty_port_init(&pp->port);
	pp->port.ops = &pinpong_tty_port_ops;
	pp->index = index;
	ret = kfifo_alloc(&pp->xmit_fifo, 1024, GFP_KERNEL);
	if (ret) {
		tty_port_put(&pp->port);
		return ret;
	}
	INIT_WORK(&pp->work, pinpong_tty_flush_to_port);
	spin_lock_init(&pp->write_lock);
	if (index >= 6 || pinpong_tty_port_table[index]) {
		kfifo_free(&pp->xmit_fifo);
		tty_port_put(&pp->port);
		return -EINVAL;
	}
	pinpong_tty_port_table[index] = pp;
	pinpont_port = pp;
	pp->tty_dev = tty_port_register_device(&pp->port, pinpong_tty_driver,
					       index, NULL);
	if (IS_ERR(pp->tty_dev)) {
		ret = PTR_ERR(pp->tty_dev);
		pinpong_tty_port_table[index] = NULL;
		pinpont_port = NULL;
		tty_port_put(&pp->port);
		return ret;
	}
	dev_set_drvdata(pp->tty_dev, pp);
	ret = sysfs_create_group(&pp->tty_dev->kobj, &pinpong_tty_attr_group);
	if (ret) {
		tty_unregister_device(pinpong_tty_driver, index);
		pinpong_tty_port_remove(pp);
		pinpont_port = NULL;
		return ret;
	}
	platform_set_drvdata(pdev, pp);
	return 0;
}

static void pinpong_tty_port_platform_remove(struct platform_device *pdev)
{
	struct pinpong_tty_port *port = platform_get_drvdata(pdev);

	platform_set_drvdata(pdev, NULL);
	if (port && port->tty_dev) {
		dev_set_drvdata(port->tty_dev, NULL);
		sysfs_remove_group(&port->tty_dev->kobj, &pinpong_tty_attr_group);
		tty_unregister_device(pinpong_tty_driver, port->index);
	}
	pinpong_tty_port_remove(port);
	if (pinpont_port == port)
		pinpont_port = NULL;
}

static int init_pinpong_tty_driver(void)
{
	struct tty_driver *driver;

	driver = tty_alloc_driver(6, TTY_DRIVER_RESET_TERMIOS |
				  TTY_DRIVER_REAL_RAW | TTY_DRIVER_DYNAMIC_DEV);
	if (IS_ERR(driver))
		return PTR_ERR(driver);
	pinpong_tty_driver = driver;
	driver->driver_name = "pinpong_tty_driver";
	driver->name = "ttySP";
	driver->major = 0;
	driver->minor_start = 0;
	driver->type = TTY_DRIVER_TYPE_SERIAL;
	driver->subtype = SERIAL_TYPE_NORMAL;
	driver->init_termios = tty_std_termios;
	driver->ops = &pinpong_tty_ops;
	return tty_register_driver(driver);
}

struct pinpong_tty_port_platform_config pinpong_tty_port0_config = {
	.port_index = 0,
};

static struct platform_device pinpong_tty_port_platform_device = {
	.name = "pinpong_tty_port",
	.id = -1,
	.dev = {
		.platform_data = &pinpong_tty_port0_config,
		.release = pinpong_tty_port_dev_release,
	},
};

static struct platform_driver pinpong_tty_port_platform_driver = {
	.probe = pinpong_tty_port_platform_probe,
	.remove = pinpong_tty_port_platform_remove,
	.driver.name = "pinpong_tty_port",
};

int pinpong_linux_serial_init(void)
{
	int ret;

	ret = platform_device_register(&pinpong_tty_port_platform_device);
	if (ret)
		return ret;
	ret = init_pinpong_tty_driver();
	if (ret)
		goto err_pdev;
	ret = platform_driver_register(&pinpong_tty_port_platform_driver);
	if (ret)
		goto err_driver;
	return 0;
err_driver:
	tty_unregister_driver(pinpong_tty_driver);
	tty_driver_kref_put(pinpong_tty_driver);
	pinpong_tty_driver = NULL;
err_pdev:
	platform_device_unregister(&pinpong_tty_port_platform_device);
	return ret;
}

void pinpong_linux_serial_exit(void)
{
	platform_driver_unregister(&pinpong_tty_port_platform_driver);
	if (pinpong_tty_driver) {
		tty_unregister_driver(pinpong_tty_driver);
		tty_driver_kref_put(pinpong_tty_driver);
		pinpong_tty_driver = NULL;
	}
	platform_device_unregister(&pinpong_tty_port_platform_device);
}

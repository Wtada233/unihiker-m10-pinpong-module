// SPDX-License-Identifier: GPL-2.0
/*
 * Virtual I2C adapter /dev/i2c-4 backed by the GD32 firmware.
 * Reconstructed from the vendor module and adapted to mainline Linux 7.4.
 */

#include "pinpong.h"

static int smbus_read(u8 addr, u8 *rx_buf, u8 len)
{
	u8 data[32] = { 0x11, addr };
	u8 tx[32], rx[256];
	int ret;

	protocol_default_init(tx, data, 4, 1, 6, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 9);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx, 6);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx, 6, tx[0], tx[8], tx[2]) != 0)
		return -EIO;
	*rx_buf = rx[3];
	return 0;
}

static int smbus_write(u8 addr, const u8 *send, u8 len, u8 cmd)
{
	u8 data[64], tx[64], rx[64];
	int ret;

	if (len > 61)
		return -EINVAL;
	data[0] = 0x11;
	data[1] = addr;
	data[2] = 1;
	data[3] = cmd;
	if (len)
		memcpy(data + 4, send, len);
	protocol_default_init(tx, data, len + 4, 1, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, len + 9);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx, 6);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx, 6, tx[0], tx[len + 8], tx[2]) != 0)
		return -EIO;
	return 0;
}

static int smbus_read_data(u8 addr, u8 *rx_buf, u8 len, u8 cmd)
{
	u8 data[64] = { 0x11, addr, len, len };
	u8 tx[64], rx[512];
	int ret;

	protocol_default_init(tx, data, 3, 1, 3, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 8);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx, len + 5);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return -EIO;
	if (ret != len + 5)
		return -EIO;
	if (anaysis_reply_data(rx, len + 5, tx[0], tx[7], tx[2]) != 0)
		return -EIO;
	if (rx_buf)
		memcpy(rx_buf, rx + 3, len);
	return 0;
}

static int pinpong_i2c1_master_xfer(struct i2c_adapter *adap,
				    struct i2c_msg *msgs, int num)
{
	int ret;

	if (!msgs || num < 1)
		return -EINVAL;
	if (num == 1) {
		struct i2c_msg *m = &msgs[0];

		if (m->flags & I2C_M_RD) {
			if (!m->len)
				return 1;
			ret = smbus_read_data(m->addr, m->buf, m->len, 0);
		} else {
			if (!m->len)
				return 1;
			if (m->len == 1)
				ret = smbus_write(m->addr, NULL, 0, m->buf[0]);
			else
				ret = smbus_write(m->addr, m->buf + 1,
						  m->len - 1, m->buf[0]);
		}
		return ret ? ret : 1;
	}
	if (num != 2 || (msgs[0].flags & I2C_M_RD) ||
	    !(msgs[1].flags & I2C_M_RD))
		return -EOPNOTSUPP;
	if (!msgs[0].len)
		return -EINVAL;
	if (msgs[0].len == 1) {
		ret = smbus_read_data(msgs[0].addr, msgs[1].buf, msgs[1].len,
				      msgs[0].buf[0]);
	} else {
		ret = smbus_write(msgs[0].addr, msgs[0].buf + 1,
				  msgs[0].len - 1, msgs[0].buf[0]);
		if (ret)
			return ret;
		ret = smbus_read_data(msgs[1].addr, msgs[1].buf, msgs[1].len,
				      msgs[0].buf[0]);
	}
	return ret ? ret : 2;
}

static s32 pinpong_i2c1_smbus_xfer(struct i2c_adapter *adapter, u16 addr,
				   u16 flags, char read_write, u8 cmd,
				   int size, union i2c_smbus_data *data)
{
	u8 tmp[256];
	u8 addr8 = (u8)addr;
	int ret;

	switch (size) {
	case I2C_SMBUS_QUICK: {
		u8 w[2] = { 0x11, addr8 };
		u8 tx[25], rx[25];

		protocol_default_init(tx, w, 2, 1, 7, get_random_u8());
		mutex_lock(&uart_mutex);
		ret = pinpong_control_uart_write((char *)tx, 7);
		if (ret >= 0)
			ret = pinpong_control_uart_read((char *)rx, 6);
		mutex_unlock(&uart_mutex);
		if (ret < 0 || ret != 6)
			return -EIO;
		if (anaysis_reply_data(rx, 6, tx[0], tx[6], tx[2]) != 0)
			return -EIO;
		return 0;
	}
	case I2C_SMBUS_BYTE:
		if (read_write == I2C_SMBUS_READ) {
			ret = smbus_read(addr8, tmp, 240);
			if (!ret)
				data->byte = tmp[0];
			return ret;
		}
		return smbus_write(addr8, NULL, 0, cmd);
	case I2C_SMBUS_BYTE_DATA:
		if (read_write == I2C_SMBUS_READ) {
			ret = smbus_read_data(addr8, tmp, 1, cmd);
			if (!ret)
				data->byte = tmp[0];
			return ret;
		}
		return smbus_write(addr8, &data->byte, 1, cmd);
	case I2C_SMBUS_WORD_DATA:
		if (read_write == I2C_SMBUS_READ) {
			u16 v;

			ret = smbus_read_data(addr8, tmp, 2, cmd);
			if (!ret) {
				v = tmp[0] | (tmp[1] << 8);
				data->word = (v >> 8) | (v << 8);
			}
			return ret;
		}
		return smbus_write(addr8, (u8 *)&data->word, 2, cmd);
	case I2C_SMBUS_BLOCK_DATA:
		if (read_write == I2C_SMBUS_READ) {
			u8 len = data->block[0];

			ret = smbus_read_data(addr8, tmp, len, cmd);
			if (!ret)
				memcpy(data->block + 1, tmp, len);
			return ret;
		}
		return smbus_write(addr8, data->block + 1, data->block[0], cmd);
	default:
		return -EOPNOTSUPP;
	}
}

static u32 pinpong_i2c1_functionality(struct i2c_adapter *adap)
{
	return 0xeff0009;
}

static const struct i2c_algorithm pinpong_i2c1_algo = {
	.master_xfer = pinpong_i2c1_master_xfer,
	.smbus_xfer = pinpong_i2c1_smbus_xfer,
	.functionality = pinpong_i2c1_functionality,
};

struct pinpong_i2c_bus {
	struct i2c_adapter adap;
};

static void pp_i2c_release(struct device *dev) { }

static int pp_i2c_probe(struct platform_device *pdev)
{
	struct pinpong_i2c_bus *bus;
	int ret;

	bus = devm_kzalloc(&pdev->dev, sizeof(*bus), GFP_KERNEL);
	if (!bus)
		return -ENOMEM;
	bus->adap.owner = THIS_MODULE;
	bus->adap.algo = &pinpong_i2c1_algo;
	bus->adap.class = 1;
	bus->adap.nr = 4;
	strscpy(bus->adap.name, "pinpong_i2c1_adapter",
		sizeof(bus->adap.name));
	bus->adap.dev.parent = &pdev->dev;
	platform_set_drvdata(pdev, bus);
	ret = i2c_add_numbered_adapter(&bus->adap);
	if (ret)
		platform_set_drvdata(pdev, NULL);
	return ret;
}

static void pp_i2c_remove(struct platform_device *pdev)
{
	struct pinpong_i2c_bus *bus = platform_get_drvdata(pdev);

	if (bus) {
		i2c_del_adapter(&bus->adap);
		platform_set_drvdata(pdev, NULL);
	}
}

static struct platform_device pp_i2c_pdev = {
	.name = "pinpong_i2c1",
	.id = -1,
	.dev.release = pp_i2c_release,
};

static struct platform_driver pp_i2c_pdrv = {
	.probe = pp_i2c_probe,
	.remove = pp_i2c_remove,
	.driver.name = "pinpong_i2c1",
};

int pinpong_linux_i2c1_init(void)
{
	int ret = platform_device_register(&pp_i2c_pdev);

	if (!ret)
		ret = platform_driver_register(&pp_i2c_pdrv);
	if (ret)
		platform_device_unregister(&pp_i2c_pdev);
	return ret;
}

void pinpong_linux_i2c1_exit(void)
{
	platform_driver_unregister(&pp_i2c_pdrv);
	platform_device_unregister(&pp_i2c_pdev);
}

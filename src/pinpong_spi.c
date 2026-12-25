// SPDX-License-Identifier: GPL-2.0
/*
 * Virtual SPI controllers (/dev/spidev3.0 and /dev/spidev4.0) backed by the
 * GD32 firmware.  Reconstructed from the vendor module and adapted to
 * mainline Linux 7.4.
 */

#include "pinpong.h"

struct pp_spi {
	struct spi_controller *master;
	struct spi_device *device;
	u32 speed;
	bool hw_inited;
	int bus_num;
};

static struct pp_spi pp_spi_devs[2];

static int spi_do_xfer(u8 *txbuf, u8 *rxbuf, int len, u8 header)
{
	u8 data[255], tx_buf[255], rx_buf[255];
	u8 txlen, rxlen;
	int ret;

	data[0] = header;
	memcpy(data + 1, txbuf, len);
	txlen = len + 6;
	rxlen = len + 5;
	if (txlen > 255 || rxlen > 254)
		return -EINVAL;
	protocol_default_init(tx_buf, data, len + 1, 2, 2, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx_buf, txlen);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx_buf, rxlen);
	mutex_unlock(&uart_mutex);
	if (ret < 0)
		return ret;
	if (ret != rxlen)
		return -EIO;
	if (anaysis_reply_data(rx_buf, rxlen, tx_buf[0], tx_buf[txlen - 1],
			       tx_buf[2]) != 0)
		return -EIO;
	memcpy(rxbuf, rx_buf + 3, len);
	return 0;
}

static int spi_transfer_data(u8 *txbuf, u8 *rxbuf, int len)
{
	if (!txbuf || !rxbuf || len < 1)
		return -EINVAL;
	if (len < 250)
		return spi_do_xfer(txbuf, rxbuf, len, 0);
	else {
		int chunks = len / 249 - (len % 249 == 0 ? 1 : 0);
		int i, off = 0;
		int ret;

		for (i = 0; i < chunks; i++) {
			ret = spi_do_xfer(txbuf + off, rxbuf + off, 249,
					  i == 0 ? 0x80 : 0);
			if (ret)
				return ret;
			off += 249;
		}
		if (off < len) {
			ret = spi_do_xfer(txbuf + off, rxbuf + off, len - off,
					  0x40);
			if (ret)
				return ret;
		}
	}
	return 0;
}

static u8 spi_speed_code(u32 speed_hz)
{
	if (speed_hz < 400001)
		return 0xff;
	if (speed_hz < 800001)
		return 0x80;
	if (speed_hz < 1600001)
		return 0x40;
	if (speed_hz < 3200001)
		return 0x20;
	if (speed_hz < 6400001)
		return 0x10;
	if (speed_hz < 12800001)
		return 8;
	if (speed_hz < 25600001)
		return 4;
	return 2;
}

static int pinpong_spi_set(struct pp_spi *sp, u32 speed_hz, u8 mode,
			   u8 endpoint, u8 cs)
{
	u8 data[5] = { 0, mode, spi_speed_code(speed_hz), endpoint, cs };
	u8 tx[16], rx[16];
	int ret;

	protocol_default_init(tx, data, 5, 2, 7, get_random_u8());
	mutex_lock(&uart_mutex);
	ret = pinpong_control_uart_write((char *)tx, 10);
	if (ret >= 0)
		ret = pinpong_control_uart_read((char *)rx, 6);
	mutex_unlock(&uart_mutex);
	if (ret < 0 || ret != 6)
		return -EIO;
	if (anaysis_reply_data(rx, 6, tx[0], tx[9], tx[2]) != 0)
		return -EIO;
	return 0;
}

static int pp_spi_setup(struct spi_device *spi)
{
	struct pp_spi *sp = spi_controller_get_devdata(spi->controller);

	if (spi->max_speed_hz)
		sp->speed = spi->max_speed_hz;
	spi->bits_per_word = 8;
	return 0;
}

static void pp_spi_cleanup(struct spi_device *spi)
{
	spi->controller_data = NULL;
}

static int pp_spi_xfer_msg(struct spi_controller *master,
			   struct spi_message *msg)
{
	struct pp_spi *sp = spi_controller_get_devdata(master);
	struct spi_transfer *xfer;
	int ret = 0;

	if (!sp->hw_inited && msg->spi) {
		u32 speed = msg->spi->max_speed_hz ? msg->spi->max_speed_hz :
						    sp->speed;

		sp->speed = speed;
		pinpong_spi_set(sp, speed, msg->spi->mode, 0x10,
				msg->spi->chip_select[0]);
		sp->hw_inited = true;
	}
	msg->actual_length = 0;
	msg->status = 0;
	list_for_each_entry(xfer, &msg->transfers, transfer_list) {
		if (xfer->len) {
			ret = spi_transfer_data((u8 *)xfer->tx_buf, xfer->rx_buf,
						xfer->len);
			if (ret) {
				msg->status = ret;
				goto done;
			}
			msg->actual_length += xfer->len;
		}
		if (xfer->delay.value)
			spi_delay_exec(&xfer->delay, xfer);
	}
done:
	spi_finalize_current_message(master);
	return 0;
}

static int pp_spi_probe(struct platform_device *pdev)
{
	struct pp_spi *sp;
	struct spi_controller *master;
	struct spi_board_info bi = {
		.modalias = "spi-sensor",
	};
	int ret;

	if (pdev->id < 0 || pdev->id >= 2)
		return -EINVAL;
	sp = &pp_spi_devs[pdev->id];
	sp->bus_num = pdev->id == 0 ? 3 : 4;
	if (!sp->speed)
		sp->speed = 6400000;
	master = spi_alloc_host(&pdev->dev, 0);
	if (!master)
		return -ENOMEM;
	sp->master = master;
	spi_controller_set_devdata(master, sp);
	master->bus_num = sp->bus_num;
	master->num_chipselect = 1;
	master->mode_bits = SPI_CPHA | SPI_CPOL | SPI_LSB_FIRST;
	master->setup = pp_spi_setup;
	master->cleanup = pp_spi_cleanup;
	master->transfer_one_message = pp_spi_xfer_msg;
	ret = spi_register_controller(master);
	if (ret) {
		spi_controller_put(master);
		sp->master = NULL;
		return ret;
	}
	platform_set_drvdata(pdev, sp);
	bi.bus_num = sp->bus_num;
	bi.max_speed_hz = 0;
	sp->device = spi_new_device(master, &bi);
	if (!sp->device) {
		spi_unregister_controller(master);
		sp->master = NULL;
		return -ENOMEM;
	}
	return 0;
}

static void pp_spi_remove(struct platform_device *pdev)
{
	struct pp_spi *sp = platform_get_drvdata(pdev);

	if (!sp)
		return;
	if (sp->device) {
		spi_unregister_device(sp->device);
		sp->device = NULL;
	}
	if (sp->master) {
		spi_unregister_controller(sp->master);
		sp->master = NULL;
	}
	sp->hw_inited = false;
}

static void pp_spi_release(struct device *dev) { }

static struct platform_device pp_spi_pdevs[2] = {
	{
		.name = "pinpong-spi",
		.id = 0,
		.dev.release = pp_spi_release,
	},
	{
		.name = "pinpong-spi",
		.id = 1,
		.dev.release = pp_spi_release,
	},
};

static struct platform_driver pp_spi_pdrv = {
	.probe = pp_spi_probe,
	.remove = pp_spi_remove,
	.driver.name = "pinpong-spi",
};

static int pp_spi_refcount;

static int pp_spi_register(int idx)
{
	int ret;

	if (pp_spi_refcount == 0) {
		ret = platform_driver_register(&pp_spi_pdrv);
		if (ret)
			return ret;
	}
	ret = platform_device_register(&pp_spi_pdevs[idx]);
	if (ret) {
		if (pp_spi_refcount == 0)
			platform_driver_unregister(&pp_spi_pdrv);
		return ret;
	}
	pp_spi_refcount++;
	return 0;
}

static void pp_spi_unregister(int idx)
{
	platform_device_unregister(&pp_spi_pdevs[idx]);
	if (pp_spi_refcount > 0)
		pp_spi_refcount--;
	if (pp_spi_refcount == 0)
		platform_driver_unregister(&pp_spi_pdrv);
}

int pinpong_linux_spi0_init(void)
{
	return pp_spi_register(0);
}

void pinpong_linux_spi0_exit(void)
{
	pp_spi_unregister(0);
}

int pinpong_linux_spi1_init(void)
{
	return pp_spi_register(1);
}

void pinpong_linux_spi1_exit(void)
{
	pp_spi_unregister(1);
}

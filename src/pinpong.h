/* SPDX-License-Identifier: GPL-2.0 */
/*
 * UNIHIKER M10 pinpong Linux platform driver.
 * Reconstructed from the vendor pinpong_linux_module_6_1.ko and adapted to
 * mainline Linux 7.4.
 */
#ifndef _PINPONG_LINUX_MODULE_H
#define _PINPONG_LINUX_MODULE_H

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/kthread.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/random.h>
#include <linux/gpio/driver.h>
#include <linux/workqueue.h>
#include <linux/kfifo.h>
#include <linux/tty.h>
#include <linux/tty_driver.h>
#include <linux/tty_flip.h>
#include <linux/tty_port.h>
#include <linux/spi/spi.h>
#include <linux/i2c.h>
#include <linux/pwm.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/ioctl.h>

/* module parameters */
extern long dev_iic1;
extern long dev_spi0;
extern long dev_spi1;
extern long dev_uart;
extern long dev_pwm;
extern long dev_gpio;
extern long dev_adc;
extern long dev_ws2812;
extern long dev_buzz;
extern long dev_dht;
extern long dev_imu20689;
extern long dev_18b20;
extern long dev_sr04;
extern long dev_ir_send;
extern long dev_ir_recv;
extern long dev_config;

/* core shared state */
extern struct mutex uart_mutex;
extern int uart_flag;
extern u8 gpio_state[48];

/* pinpong_protocol.c */
unsigned char pinpong_crc8(unsigned char *data, int data_len);
void protocol_default_init(u8 *frame, u8 *data, u8 len, u8 type, u8 cmd, u8 num);
int anaysis_reply_data(u8 *rx, u8 rx_len, u8 expect_head, u8 expect_tail,
		       u8 expect_cmd);

/* pinpong_core.c */
int pinpong_control_uart_read(char *buf, size_t len);
ssize_t pinpong_control_uart_write(char *buf, size_t len);
int pinpong_control_uart_init(void);
void pinpong_control_uart_exit(void);
void gd32v_reset(void);
int pp_exchange(u8 type, u8 cmd, const u8 *payload, u8 plen,
		u8 *rx, u8 rxlen);
void pp_uart_recv(u8 *buf, u8 len);

/* subsystem init/exit */
int pinpong_linux_i2c1_init(void);
void pinpong_linux_i2c1_exit(void);
int pinpong_linux_spi0_init(void);
void pinpong_linux_spi0_exit(void);
int pinpong_linux_spi1_init(void);
void pinpong_linux_spi1_exit(void);
int pinpong_linux_pwm_init(void);
void pinpong_linux_pwm_exit(void);
int pinpong_linux_gpio_init(void);
void pinpong_linux_gpio_exit(void);
int pinpong_linux_adc_init(void);
void pinpong_linux_adc_exit(void);
int pinpong_linux_serial_init(void);
void pinpong_linux_serial_exit(void);
int pinpong_linux_2812_init(void);
void pinpong_linux_2812_exit(void);
int pinpong_linux_dht_init(void);
void pinpong_linux_dht_exit(void);
int pinpong_linux_ds18b20_init(void);
void pinpong_linux_ds18b20_exit(void);
int pinpong_linux_buzzer_init(void);
void pinpong_linux_buzzer_exit(void);
int pinpong_linux_icm20689_init(void);
void pinpong_linux_icm20689_exit(void);
int pinpong_linux_sr04_init(void);
void pinpong_linux_sr04_exit(void);
int pinpong_linux_gp2y_init(void);
void pinpong_linux_gp2y_exit(void);
int pinpong_linux_ir_init(void);
void pinpong_linux_ir_exit(void);
int pinpong_linux_count_init(void);
void pinpong_linux_count_exit(void);
int pinpong_config_init(void);
void pinpong_config_exit(void);

#endif

# Build: make -C mainline-kernel/.work/kbuild M=$(pwd) ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules
obj-m += pinpong_linux_module.o
pinpong_linux_module-y := src/pinpong_protocol.o src/pinpong_core.o \
	src/pinpong_gpio_adc.o src/pinpong_sensors.o src/pinpong_i2c.o \
	src/pinpong_spi.o src/pinpong_pwm.o src/pinpong_serial.o

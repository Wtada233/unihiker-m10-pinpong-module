// SPDX-License-Identifier: GPL-2.0
/*
 * Virtual PWM controller backed by the GD32 firmware.
 * Reconstructed from the vendor module and adapted to mainline Linux 7.4.
 */

#include "pinpong.h"

#define PP_PWM_CHANNELS 32

struct pp_pwm_priv {
	struct pwm_state cache[PP_PWM_CHANNELS];
	bool opened[PP_PWM_CHANNELS];
};

static int pp_send_cmd(u8 type, u8 cmd, const u8 *payload, u8 plen,
		       u8 *rx, u8 rxlen)
{
	return pp_exchange(type, cmd, payload, plen, rx, rxlen);
}

static int pp_pwm_open(u8 ch)
{
	u8 data[1] = { ch }, rx[6];

	return pp_send_cmd(5, 1, data, 1, rx, 6);
}

static int pp_pwm_close(u8 ch)
{
	u8 data[1] = { ch }, rx[6];
	int ret;

	ret = pp_send_cmd(5, 5, data, 1, rx, 6);
	return ret;
}

static int pp_pwm_set_polarity(u8 ch, u8 polarity)
{
	u8 data[3] = { ch, 0xf1, polarity }, rx[6];

	return pp_send_cmd(5, 2, data, 3, rx, 6);
}

static int pp_pwm_config_pd(u8 ch, u32 duty_ns, u32 period_ns)
{
	u8 data[10], rx[6];

	data[0] = ch;
	data[1] = 0xf2;
	memcpy(data + 2, &duty_ns, 4);
	memcpy(data + 6, &period_ns, 4);
	return pp_send_cmd(5, 2, data, 10, rx, 6);
}

static int pp_pwm_set_enable(u8 ch, bool en)
{
	u8 data[3] = { ch, 0xf4, en ? 1 : 0 }, rx[6];

	return pp_send_cmd(5, 2, data, 3, rx, 6);
}

static int pp_pwm_request(struct pwm_chip *chip, struct pwm_device *pwm)
{
	return pp_pwm_open(pwm->hwpwm);
}

static void pp_pwm_free(struct pwm_chip *chip, struct pwm_device *pwm)
{
	struct pp_pwm_priv *priv = pwmchip_get_drvdata(chip);

	pp_pwm_close(pwm->hwpwm);
	if (pwm->hwpwm < PP_PWM_CHANNELS)
		priv->opened[pwm->hwpwm] = false;
}

static int pp_pwm_apply(struct pwm_chip *chip, struct pwm_device *pwm,
			const struct pwm_state *state)
{
	struct pp_pwm_priv *priv = pwmchip_get_drvdata(chip);
	unsigned int ch = pwm->hwpwm;
	bool first;
	int ret;

	if (ch >= PP_PWM_CHANNELS)
		return -EINVAL;
	first = !priv->opened[ch];
	if (first) {
		ret = pp_pwm_open(ch);
		if (ret)
			return ret;
		priv->opened[ch] = true;
	}
	if (first || state->polarity != priv->cache[ch].polarity) {
		ret = pp_pwm_set_polarity(ch, state->polarity);
		if (ret)
			return ret;
	}
	if (first || state->period != priv->cache[ch].period ||
	    state->duty_cycle != priv->cache[ch].duty_cycle) {
		ret = pp_pwm_config_pd(ch, state->duty_cycle, state->period);
		if (ret)
			return ret;
	}
	if (first || state->enabled != priv->cache[ch].enabled) {
		ret = pp_pwm_set_enable(ch, state->enabled);
		if (ret)
			return ret;
	}
	priv->cache[ch] = *state;
	return 0;
}

static int pp_pwm_get_state(struct pwm_chip *chip, struct pwm_device *pwm,
			    struct pwm_state *state)
{
	struct pp_pwm_priv *priv = pwmchip_get_drvdata(chip);
	unsigned int ch = pwm->hwpwm;

	if (ch >= PP_PWM_CHANNELS)
		return -EINVAL;
	*state = priv->cache[ch];
	return 0;
}

static const struct pwm_ops pp_pwm_ops = {
	.request = pp_pwm_request,
	.free = pp_pwm_free,
	.apply = pp_pwm_apply,
	.get_state = pp_pwm_get_state,
};

static void pp_pwm_release(struct device *dev) { }

static int pp_pwm_probe(struct platform_device *pdev)
{
	struct pwm_chip *chip;
	struct pp_pwm_priv *priv;
	int ret;

	chip = pwmchip_alloc(&pdev->dev, PP_PWM_CHANNELS, sizeof(*priv));
	if (IS_ERR(chip))
		return PTR_ERR(chip);
	priv = pwmchip_get_drvdata(chip);
	memset(priv, 0, sizeof(*priv));
	chip->ops = &pp_pwm_ops;
	ret = pwmchip_add(chip);
	if (ret) {
		pwmchip_put(chip);
		return ret;
	}
	platform_set_drvdata(pdev, chip);
	return 0;
}

static void pp_pwm_remove(struct platform_device *pdev)
{
	struct pwm_chip *chip = platform_get_drvdata(pdev);
	struct pp_pwm_priv *priv;
	unsigned int i;

	if (!chip)
		return;
	priv = pwmchip_get_drvdata(chip);
	for (i = 0; i < PP_PWM_CHANNELS; i++) {
		if (priv->opened[i]) {
			pp_pwm_set_enable(i, false);
			pp_pwm_close(i);
			priv->opened[i] = false;
		}
	}
	pwmchip_remove(chip);
	pwmchip_put(chip);
}

static struct platform_device pp_pwm_pdev = {
	.name = "pinpong-pwm",
	.id = -1,
	.dev.release = pp_pwm_release,
};

static struct platform_driver pp_pwm_pdrv = {
	.probe = pp_pwm_probe,
	.remove = pp_pwm_remove,
	.driver.name = "pinpong-pwm",
};

int pinpong_linux_pwm_init(void)
{
	int ret = platform_device_register(&pp_pwm_pdev);

	if (!ret)
		ret = platform_driver_register(&pp_pwm_pdrv);
	if (ret)
		platform_device_unregister(&pp_pwm_pdev);
	return ret;
}

void pinpong_linux_pwm_exit(void)
{
	platform_driver_unregister(&pp_pwm_pdrv);
	platform_device_unregister(&pp_pwm_pdev);
}

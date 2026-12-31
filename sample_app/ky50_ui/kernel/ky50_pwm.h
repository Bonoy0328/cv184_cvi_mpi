/* SPDX-License-Identifier: GPL-2.0 */
#ifndef KY50_PWM_H
#define KY50_PWM_H
#include <linux/pwm.h>

/* CV184x pwm_cv_disable() writes PERIOD=1 but the PWM core retains the
 * requested period/duty across pwm_free(). On an identical reopen the
 * core would skip .config, then .enable would start that one-tick period.
 * While gated, make the request distinct before restoring the exact duty.
 * Both callers route steady 0/100% separately. Never disturb a live PWM.
 */
static inline int ky50_pwm_config(struct pwm_device *pwm, int duty, int period)
{
    struct pwm_state state;
    int rc;

    pwm_get_state(pwm, &state);
    if (!state.enabled && state.period == period && state.duty_cycle == duty) {
        rc = pwm_config(pwm, duty + 1, period);
        if (rc)
            return rc;
    }
    return pwm_config(pwm, duty, period);
}
#endif

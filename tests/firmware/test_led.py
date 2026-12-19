"""Exercise LED startup against a simulated SPI first-transfer disturbance."""

from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
STUBS = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

struct device { int unused; };
struct led_rgb { uint8_t r, g, b; };
struct led_dt_spec { const struct device *dev; uint32_t index; };
struct k_work { void (*handler)(struct k_work *); };
static const struct device test_device;
static bool ready = true;
static unsigned transfers, fail_at, logs;
static struct led_rgb latched;
static uint8_t brightness;

#define DEVICE_DT_GET(node) (&test_device)
#define DT_ALIAS(name) 0
#define LED_DT_SPEC_GET(node) { .dev = &test_device, .index = 0 }
#define LED_BRIGHTNESS_MAX 100
#define K_MUTEX_DEFINE(name) static int name
#define K_FOREVER 0
#define ARG_UNUSED(arg) (void)(arg)
#define LOG_LEVEL_INF 0
#define LOG_MODULE_REGISTER(...)
#define LOG_ERR(...) (++logs)
#define K_WORK_DEFINE(name, callback) static struct k_work name = { callback }

static bool device_is_ready(const struct device *dev) { (void)dev; return ready; }
static void k_mutex_lock(int *lock, int timeout) { (void)lock; (void)timeout; }
static void k_mutex_unlock(int *lock) { (void)lock; }
static int k_work_submit(struct k_work *work) { work->handler(work); return 1; }
__attribute__((unused)) static int led_strip_update_rgb(
    const struct device *dev, struct led_rgb *pixel, size_t count)
{
    (void)dev;
    (void)count;
    ++transfers;
    if (transfers == fail_at) return -5;
    if (transfers == 1) latched.g = 16;
    else latched = *pixel;
    return 0;
}
__attribute__((unused)) static int led_set_brightness_dt(
    const struct led_dt_spec *spec, uint8_t value)
{
    (void)spec;
    ++transfers;
    brightness = value;
    return 0;
}
"""
CHECKS = r"""
#include <assert.h>

static void reset(void)
{
    ready = true;
    transfers = fail_at = logs = 0;
    brightness = 0;
    latched = (struct led_rgb){0};
}

int main(void)
{
    bool available;
    uint8_t colour;
    zf_led_init();
    zf_led_status(&colour, &available);
    assert(available && colour == 0);
    assert(latched.r == 0 && latched.g == 0 && latched.b == 0);
    assert(zf_led_request(4) == 0);
    zf_led_status(&colour, &available);
    assert(available && colour == 4 && latched.b == 16);

    for (unsigned failure = 1; failure <= 2; ++failure) {
        reset();
        fail_at = failure;
        zf_led_init();
        zf_led_status(&colour, &available);
        assert(!available && colour == 0 && logs == 1);
        assert(transfers == failure);
        assert(zf_led_request(4) == -ENODEV);
    }

    reset();
    ready = false;
    zf_led_init();
    zf_led_status(&colour, &available);
    assert(!available && colour == 0 && transfers == 0 && logs == 1);
    return 0;
}
"""
GPIO_CHECKS = r"""
#include <assert.h>

int main(void)
{
    bool available;
    uint8_t state;

    zf_led_init();
    zf_led_status(&state, &available);
    assert(available && state == 0 && brightness == 0);
    assert(zf_led_request(1) == 0);
    zf_led_status(&state, &available);
    assert(available && state == 1 && brightness == 100);
    assert(zf_led_request(2) == -EINVAL);
    assert(zf_led_request(0) == 0);
    zf_led_status(&state, &available);
    assert(available && state == 0 && brightness == 0);

    ready = false;
    transfers = 0;
    zf_led_init();
    zf_led_status(&state, &available);
    assert(!available && state == 0 && transfers == 0);
    return 0;
}
"""


class LedStartupTests(unittest.TestCase):
    def test_startup_clears_first_transfer_colour_and_reports_failures(self):
        with tempfile.TemporaryDirectory(prefix="zephyrforge-led-") as directory:
            temp = Path(directory)
            for name in ("device.h", "devicetree.h", "drivers/led.h", "drivers/led_strip.h",
                         "kernel.h", "logging/log.h", "sys/util.h"):
                header = temp / "zephyr" / name
                header.parent.mkdir(parents=True, exist_ok=True)
                if name == "devicetree.h":
                    header.write_text("#define DT_NODELABEL(node) 0\n#define DT_NODE_EXISTS(node) 1\n"
                                      "#define DT_ALIAS(name) 0\n")
                elif name == "sys/util.h":
                    header.write_text("#define IS_ENABLED(config) config\n")
                else:
                    header.touch()
            source = temp / "test_led.c"
            source.write_text(STUBS + '\n#include "platform/led.c"\n#include "platform/led/rgb.c"\n' + CHECKS)
            executable = temp / "test_led"
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DCONFIG_ZF_LED=1",
                            "-I", str(temp), "-I", str(ROOT / "firmware/src"),
                            str(source), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)

    def test_gpio_led_exposes_binary_state(self):
        with tempfile.TemporaryDirectory(prefix="zephyrforge-led-gpio-") as directory:
            temp = Path(directory)
            for name in ("device.h", "devicetree.h", "drivers/led.h", "drivers/led_strip.h",
                         "kernel.h", "logging/log.h", "sys/util.h"):
                header = temp / "zephyr" / name
                header.parent.mkdir(parents=True, exist_ok=True)
                if name == "devicetree.h":
                    header.write_text("#define DT_NODELABEL(node) 0\n#define DT_NODE_EXISTS(node) 1\n"
                                      "#define DT_ALIAS(name) 0\n")
                elif name == "sys/util.h":
                    header.write_text("#define IS_ENABLED(config) config\n")
                else:
                    header.touch()
            source = temp / "test_led_gpio.c"
            source.write_text(STUBS + '\n#include "platform/led.c"\n#include "platform/led/gpio.c"\n'
                              + GPIO_CHECKS)
            executable = temp / "test_led_gpio"
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DCONFIG_ZF_LED=1",
                            "-I", str(temp), "-I", str(ROOT / "firmware/src"),
                            str(source), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)

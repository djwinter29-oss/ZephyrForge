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

CYW43_STUBS = r"""
#include <assert.h>
#include <string.h>

#define DT_PATH(name) 0
#define DT_NODE_HAS_PROP(node, prop) 1
#define DT_GPIO_CTLR(node, prop) 0
#define DT_GPIO_PIN(node, prop) 0
#define DT_GPIO_FLAGS(node, prop) 0
#define DT_PARENT(node) 0
#define DT_NODE_HAS_COMPAT(node, compat) 1
#define GPIO_ACTIVE_LOW 1
#define BUILD_ASSERT(condition, message) _Static_assert(condition, message)
#define BIT(pin) (1u << (pin))
#define sys_cpu_to_le32(value) (value)
#define WHD_SUCCESS 0

typedef const int *whd_interface_t;
static const int test_interface;
static bool interface_ready = true;
static unsigned writes;
static uint32_t mask_written, value_written;
static int radio_result;

static whd_interface_t airoc_wifi_get_whd_interface(void)
{
    return interface_ready ? &test_interface : NULL;
}

static int whd_wifi_set_iovar_buffer(whd_interface_t interface, const char *name, void *buffer, uint16_t length)
{
    const uint32_t *command = buffer;
    assert(interface == &test_interface && strcmp(name, "gpioout") == 0 && length == 8);
    ++writes;
    mask_written = command[0];
    value_written = command[1];
    return radio_result;
}
"""

CYW43_CHECKS = r"""
int main(void)
{
    bool available;
    uint8_t state;

    zf_led_init();
    zf_led_status(&state, &available);
    assert(available && state == 0 && writes == 1 && mask_written == 1 && value_written == 0);
    assert(zf_led_request(1) == 0 && writes == 2 && mask_written == 1 && value_written == 1);
    zf_led_status(&state, &available);
    assert(available && state == 1);
    assert(zf_led_request(2) == -EINVAL && writes == 2);
    assert(zf_led_request(0) == 0 && writes == 3 && value_written == 0);

    radio_result = 1;
    assert(zf_led_request(1) == 0);
    zf_led_status(&state, &available);
    assert(!available && state == 0);

    radio_result = 0;
    interface_ready = false;
    zf_led_init();
    zf_led_status(&state, &available);
    assert(!available && writes == 4);

    interface_ready = true;
    ready = false;
    zf_led_init();
    zf_led_status(&state, &available);
    assert(!available && writes == 4);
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
            source.write_text(STUBS + '\n#include "led/led.c"\n#include "led/rgb.c"\n' + CHECKS)
            executable = temp / "test_led"
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DCONFIG_ZF_LED=1",
                            "-I", str(temp), "-I", str(ROOT / "firmware/src"),
                            str(source), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)

    def test_pico_w_led_writes_mask_and_reports_radio_failures(self):
        with tempfile.TemporaryDirectory(prefix="zephyrforge-led-cyw43-") as directory:
            temp = Path(directory)
            for name in ("airoc_wifi.h", "whd_types_int.h", "zephyr/device.h", "zephyr/devicetree.h",
                         "zephyr/drivers/gpio.h", "zephyr/kernel.h", "zephyr/logging/log.h",
                         "zephyr/sys/byteorder.h", "zephyr/sys/util.h"):
                header = temp / name
                header.parent.mkdir(parents=True, exist_ok=True)
                header.write_text("#define IS_ENABLED(config) config\n" if name.endswith("sys/util.h") else "")
            source = temp / "test_led_cyw43.c"
            source.write_text(STUBS + CYW43_STUBS + '\n#include "led/led.c"\n#include "led/cyw43.c"\n'
                              + CYW43_CHECKS)
            executable = temp / "test_led_cyw43"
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
            source.write_text(STUBS + '\n#include "led/led.c"\n#include "led/gpio.c"\n'
                              + GPIO_CHECKS)
            executable = temp / "test_led_gpio"
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-DCONFIG_ZF_LED=1",
                            "-I", str(temp), "-I", str(ROOT / "firmware/src"),
                            str(source), "-o", str(executable)], check=True)
            subprocess.run([str(executable)], check=True)

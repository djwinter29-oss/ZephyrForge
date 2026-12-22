# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 Ji Dong

"""Check the shared dashboard through real Python and .NET hosting without hardware requests."""

from contextlib import contextmanager
from pathlib import Path
from threading import Thread
import argparse
import re
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

from playwright.sync_api import Browser, Page, expect, sync_playwright
from werkzeug.serving import make_server

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / "host/python/src"))
from zephyrforge.dashboard.boards import DashboardBoards
from zephyrforge.dashboard.server import create_app

CHECKS = Path(__file__).with_name("checks.mjs").read_text()
MOCK = re.search(r"const mock = `<script>\n(.*?)</script>", CHECKS, re.DOTALL).group(1)


@contextmanager
def python_host():
    """Serve actual Python templates, asset routes, and response headers."""
    boards = DashboardBoards(discover=lambda: [])
    server = make_server("127.0.0.1", 0, create_app(boards, ROOT / "host/web/src"), threaded=True)
    thread = Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        yield f"http://127.0.0.1:{server.server_port}"
    finally:
        server.shutdown()
        thread.join()
        server.server_close()
        boards.close()


@contextmanager
def dotnet_host():
    """Run the built .NET host and stop only the process owned by this test."""
    with socket.socket() as reserved:
        reserved.bind(("127.0.0.1", 0))
        port = reserved.getsockname()[1]
    origin = f"http://127.0.0.1:{port}"
    dll = ROOT / "host/dotnet/ZephyrForge/bin/Debug/net10.0/ZephyrForge.dll"
    with tempfile.TemporaryFile(mode="w+") as output:
        process = subprocess.Popen(["dotnet", str(dll), "--port", str(port)], stdout=output, stderr=output)
        try:
            deadline = time.monotonic() + 20
            while True:
                if process.poll() is not None:
                    output.seek(0)
                    raise RuntimeError(f".NET host exited during startup:\n{output.read()}")
                try:
                    with urllib.request.urlopen(origin, timeout=1) as response:
                        if response.status == 200:
                            break
                except (OSError, urllib.error.URLError):
                    if time.monotonic() >= deadline:
                        output.seek(0)
                        raise RuntimeError(f".NET host did not become ready:\n{output.read()}")
                    time.sleep(0.1)
            yield origin
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def open_dashboard(page: Page, origin: str):
    """Load the dashboard with the configuration dialog open but non-modal, so page controls stay reachable."""
    response = page.goto(origin)
    page.evaluate("document.querySelector('#settings-dialog').show()")
    return response


def check_dashboard_layout(page: Page, origin: str, host_name: str) -> None:
    """Keep configuration accessible from the identity heading and reboot beside diagnostics."""
    for width in (320, 1280):
        page.set_viewport_size({"width": width, "height": 800})
        open_dashboard(page, origin)
        page.locator("#settings-dialog").evaluate("dialog => dialog.close()")
        opener = page.get_by_role("button", name="Device information: open boot configuration")
        expect(opener).to_be_enabled()
        identity = page.locator('section[aria-labelledby="identity-title"]')
        assert identity.locator(".identity + .pin-map-disclosure").count() == 1
        layout = page.locator('section[aria-labelledby="runtime-title"] .section-heading').evaluate("""heading => {
            const title = heading.querySelector('#runtime-title').getBoundingClientRect();
            const reboot = heading.querySelector('#reboot-control').getBoundingClientRect();
            return {titleRight: title.right, titleCenter: (title.top + title.bottom) / 2,
                rebootLeft: reboot.left, rebootCenter: (reboot.top + reboot.bottom) / 2};
        }""")
        assert layout["titleRight"] <= layout["rebootLeft"] and abs(
            layout["titleCenter"] - layout["rebootCenter"]) < 2, (width, layout)
        assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
        opener.focus()
        page.keyboard.press("Enter")
        dialog = page.locator("#settings-dialog")
        expect(dialog).to_be_visible()
        assert dialog.evaluate("node => node.matches(':modal') && node.contains(document.activeElement)")
        page.locator("#settings-close").click()
        expect(dialog).to_be_hidden()
        assert opener.evaluate("node => node === document.activeElement")
        page.locator("#reboot-control").click()
        expect(page.locator("#reboot-dialog")).to_be_visible()
        page.keyboard.press("Escape")
        expect(page.locator("#reboot-dialog")).to_be_hidden()
        assert page.evaluate("window.sharedBrowserState.reboots") == 0
    print(f"{host_name}: PASS identity configuration and diagnostic reboot layout")


def check_wireless_dialogs(page: Page, origin: str, host_name: str) -> None:
    """Exercise scan focus, preserved drafts and key copying with native browser controls."""
    viewport = page.viewport_size
    for width in (320, 1280):
        page.set_viewport_size({"width": width, "height": 800})
        open_dashboard(page, origin)
        page.wait_for_function("!document.querySelector('#settings-wifi').disabled")
        for radio, panel in (("wifi", "wifi-panel"), ("ble", "ble-key-panel")):
            expect(page.locator(f"#{panel}")).to_be_hidden()
            heading = page.locator(f"#{radio}-settings .wireless-heading")
            bounds = heading.evaluate("""row => {
                const title = row.querySelector('h3').getBoundingClientRect();
                const toggle = row.querySelector('label').getBoundingClientRect();
                return {titleTop: title.top, titleBottom: title.bottom, toggleTop: toggle.top,
                    toggleRight: toggle.right, rowRight: row.getBoundingClientRect().right};
            }""")
            if width == 320:
                assert bounds["toggleTop"] >= bounds["titleBottom"], bounds
            else:
                assert abs(bounds["toggleTop"] - bounds["titleTop"]) < 10, bounds
                assert abs(bounds["toggleRight"] - bounds["rowRight"]) < 2, bounds
        page.locator("#settings-wifi").check()
        expect(page.locator("#wifi-scan")).to_be_enabled()
        page.locator("#wifi-ssid").fill("draft-network")
        page.locator("#wifi-password").fill("draft-password")
        page.locator("#settings-wifi").uncheck()
        expect(page.locator("#wifi-panel")).to_be_hidden()
        expect(page.locator("#wifi-scan")).to_be_hidden()
        page.locator("#settings-wifi").check()
        expect(page.locator("#wifi-ssid")).to_have_value("draft-network")
        expect(page.locator("#wifi-password")).to_have_value("draft-password")
        page.locator("#wifi-scan").focus()
        page.keyboard.press("Enter")
        dialog = page.locator("#wifi-scan-dialog")
        expect(dialog).to_be_visible()
        assert dialog.evaluate("node => node.matches(':modal')")
        assert dialog.evaluate("node => node.contains(document.activeElement)")
        assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
        page.keyboard.press("Escape")
        expect(dialog).to_be_hidden()
        assert page.locator("#wifi-scan").evaluate("node => node === document.activeElement")
        expect(page.locator("#wifi-ssid")).to_have_value("draft-network")
        expect(page.locator("#wifi-password")).to_have_value("draft-password")
        expect(page.locator("#wifi-scan")).to_be_enabled()
        page.locator("#wifi-scan").click()
        page.locator(".wifi-network").click()
        expect(dialog).to_be_hidden()
        expect(page.locator("#wifi-ssid")).to_have_value("browser-network")
        assert page.locator("#wifi-password").evaluate("node => node === document.activeElement")

    page.locator("#settings-ble").check()
    for width in (320, 1280):
        page.set_viewport_size({"width": width, "height": 800})
        layout = page.locator(".bluetooth-key-actions").evaluate("""row => {
            const rect = element => {
                const bounds = element.getBoundingClientRect();
                return {left: bounds.left, right: bounds.right, top: bounds.top, bottom: bounds.bottom,
                    width: bounds.width};
            };
            return {row: rect(row), generate: rect(row.querySelector('#ble-generate')),
                copy: rect(row.querySelector('#ble-copy'))};
        }""")
        for button in ("generate", "copy"):
            assert layout["row"]["left"] <= layout[button]["left"] < layout[button]["right"] <= layout["row"]["right"]
        assert layout["generate"]["right"] <= layout["copy"]["left"], layout
        assert abs(layout["generate"]["top"] - layout["copy"]["top"]) < 1, layout
        if width == 1280:
            assert layout["generate"]["width"] + layout["copy"]["width"] < layout["row"]["width"] / 2, layout
        assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
    page.locator("#ble-generate").click()
    key = page.locator("#ble-key").input_value()
    assert re.fullmatch(r"[0-9a-f]{64}", key)
    page.locator("#settings-ble").uncheck()
    expect(page.locator("#ble-key-panel")).to_be_hidden()
    page.locator("#settings-ble").check()
    expect(page.locator("#ble-key")).to_have_value(key)
    page.evaluate("""() => Object.defineProperty(navigator, 'clipboard', {
        configurable: true, value: {writeText: async value => { window.copiedWirelessKey = value; }}
    })""")
    page.locator("#ble-copy").click()
    expect(page.locator("#ble-key-status")).to_have_text("Key copied.")
    assert page.evaluate("window.copiedWirelessKey") == key
    page.evaluate("""() => { navigator.clipboard.writeText = async () => { throw new Error('denied'); }; }""")
    page.locator("#ble-copy").click()
    expect(page.locator("#ble-key-status")).to_contain_text("Select and copy")
    page.set_viewport_size(viewport)
    print(f"{host_name}: PASS native scan dialog focus, responsive layout and Bluetooth key copy")


def check_configuration_layout(page: Page, origin: str, host_name: str) -> None:
    """Keep both radio sections compact, accessible and free of duplicated save guidance."""
    for width in (320, 1280):
        page.set_viewport_size({"width": width, "height": 900})
        open_dashboard(page, origin)
        page.wait_for_function("!document.querySelector('#settings-wifi').disabled")
        page.locator("#settings-wifi").check()
        page.locator("#settings-ble").check()
        expect(page.locator("#wireless-summary")).to_contain_text("Test a network")
        expect(page.locator("#settings-save-help")).to_be_hidden()
        assert page.locator("#settings-save").get_attribute("aria-describedby") == "wireless-summary"
        dialog = page.locator("#settings-dialog")
        layout = dialog.evaluate("""dialog => {
            const rect = element => {
                const bounds = element.getBoundingClientRect();
                return {left: bounds.left, right: bounds.right, top: bounds.top, bottom: bounds.bottom};
            };
            const wifi = dialog.querySelector('#wifi-settings');
            const bluetooth = dialog.querySelector('#ble-settings');
            return {dialog: rect(dialog), wifi: rect(wifi), bluetooth: rect(bluetooth),
                ssid: rect(dialog.querySelector('#wifi-ssid')), password: rect(dialog.querySelector('#wifi-password')),
                scroll: dialog.scrollWidth, client: dialog.clientWidth,
                scrollHeight: dialog.scrollHeight, clientHeight: dialog.clientHeight};
        }""")
        assert layout["scroll"] <= layout["client"], layout
        assert layout["wifi"]["bottom"] <= layout["bluetooth"]["top"], layout
        assert layout["dialog"]["left"] >= 0 and layout["dialog"]["right"] <= width, layout
        if width == 1280:
            assert abs(layout["ssid"]["top"] - layout["password"]["top"]) < 1, layout
            assert layout["ssid"]["right"] <= layout["password"]["left"], layout
            assert layout["scrollHeight"] <= layout["clientHeight"], layout
        else:
            assert layout["ssid"]["bottom"] <= layout["password"]["top"], layout
        page.locator("#settings-save").scroll_into_view_if_needed()
        expect(page.locator("#settings-save")).to_be_visible()
        expect(page.locator("#settings-close")).to_be_visible()

    page.evaluate("""() => {
        window.sharedBrowserState.connected.hardware.capabilities &= ~128;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#wifi-settings")).to_be_hidden()
    expect(page.locator("#ble-settings")).to_be_hidden()
    page.set_viewport_size({"width": 1280, "height": 800})
    print(f"{host_name}: PASS responsive configuration layout and distinct save guidance")


def check_native_drafts(page: Page, origin: str, host_name: str) -> None:
    """Verify inline settings do not manufacture edits and only explicit disables erase credentials."""
    for radio, bit in (("wifi", 1), ("ble", 2)):
        for enabled in (True, False):
            open_dashboard(page, origin)
            page.wait_for_function("!document.querySelector('#settings-ble').disabled")
            page.locator(f"#settings-{radio}").focus()
            page.evaluate("""({radio, bit, enabled}) => {
                const state = window.sharedBrowserState;
                state.connected.board_configuration.radios = enabled ? bit : 0;
                Object.assign(state.connected.wireless, {
                    ssid: radio === 'wifi' && enabled ? 'saved' : '',
                    ssid_hex: radio === 'wifi' && enabled ? '7361766564' : '',
                    ble_key_configured: radio === 'ble' && enabled,
                    wifi_enabled: radio === 'wifi' && enabled, ble_enabled: radio === 'ble' && enabled
                });
                document.dispatchEvent(new Event('visibilitychange'));
            }""", {"radio": radio, "bit": bit, "enabled": enabled})
            page.wait_for_function(
                "({radio, enabled}) => document.querySelector('#settings-' + radio).checked === enabled",
                arg={"radio": radio, "enabled": enabled})
            if radio == "wifi":
                assert page.locator("#wifi-panel").is_visible() == enabled
                if enabled:
                    page.locator("#wifi-cancel").click()
                    expect(page.locator("#wifi-panel")).to_be_visible()
            assert page.locator(f"#settings-{radio}").is_checked() == enabled
            assert page.locator("#settings-save").is_disabled(), "Displaying settings manufactured an edit"
            page.evaluate("document.dispatchEvent(new Event('visibilitychange'))")
            page.wait_for_timeout(30)
            assert page.locator("#settings-save").is_disabled(), "Repeated status manufactured an edit"
            if enabled:
                page.locator(f"#settings-{radio}").uncheck()
                page.locator("#settings-save").click()
                if radio == "ble":
                    expect(page.locator("#configuration-wireless-warning")).to_contain_text("permanently erases")
                page.locator("#confirm-configuration").click()
                page.wait_for_function("window.sharedBrowserState.wirelessRequests.length === 1")
                request = page.evaluate("window.sharedBrowserState.wirelessRequests[0]")
                if radio == "wifi":
                    assert request["ssid"] == request["password"] == "" and "ble_key" not in request
                else:
                    assert request["ble_key"] == "" and "ssid" not in request
            else:
                page.locator("#settings-ble").check()
                expect(page.locator("#settings-save")).to_be_disabled()
                page.locator("#ble-generate").click()
                key = page.locator("#ble-key").input_value()
                assert re.fullmatch(r"[0-9a-f]{64}", key)
                page.evaluate("document.querySelector('#settings-wifi').checked = true")
                page.locator("#settings-save").click()
                expect(page.locator("#configuration-wireless-warning")).to_contain_text("not encrypted")
                page.locator("#confirm-configuration").click()
                page.wait_for_function("window.sharedBrowserState.wirelessRequests.length === 1")
                request = page.evaluate("window.sharedBrowserState.wirelessRequests[0]")
                assert request["ble_key"] == key and request["board"]["radios"] == 2
                assert "ssid" not in request
            print(f"{host_name}: PASS native {radio} settings after remote {'enable' if enabled else 'disable'}")


def check_native_transitions(page: Page, origin: str, host_name: str) -> None:
    """Verify confirmation identity, dependent cleanup and local conflict recovery with native events."""
    open_dashboard(page, origin)
    page.wait_for_function("!document.querySelector('#settings-ble').disabled")
    page.locator("#settings-ble").check()
    page.locator("#ble-generate").click()
    page.locator("#settings-save").click()
    assert "Bluetooth radio: Disabled to Enabled" in page.locator("#configuration-dialog-wireless").inner_text()
    page.evaluate("""() => {
        const state = window.sharedBrowserState.connected;
        state.board_configuration.system_clock_mhz = 80;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    page.wait_for_function("window.sharedBrowserState.connected.board_configuration.system_clock_mhz === 80")
    page.locator("#confirm-configuration").click()
    assert page.evaluate("window.sharedBrowserState.wirelessRequests.length") == 0
    assert "confirm again" in page.locator("#settings-note").inner_text()
    page.locator("#settings-save").click()
    assert "Bluetooth radio: Disabled to Enabled" in page.locator("#configuration-dialog-wireless").inner_text()
    page.locator("#confirm-configuration").click()
    page.wait_for_function("window.sharedBrowserState.wirelessRequests.length === 1")
    assert page.evaluate("window.sharedBrowserState.wirelessRequests[0].board") == {
        "system_clock_mhz": 80, "sdcard_profile": 0, "radios": 2}
    print(f"{host_name}: PASS native renewed confirmation after a remote proposal change")

    for conflicting in (False, True):
        open_dashboard(page, origin)
        page.wait_for_function("!document.querySelector('#settings-wifi').disabled")
        page.locator("#settings-wifi").check()
        page.locator("#wifi-ssid").fill("temporary-network")
        page.locator("#wifi-connect").click()
        expect(page.locator("#wifi-status")).to_contain_text("Connected to")
        page.evaluate("window.sharedBrowserState.wifiCancelFailures = 1")
        if conflicting:
            page.locator("#settings-ble").check()
            page.evaluate("""() => {
                const state = window.sharedBrowserState;
                state.connected.wireless.ble_key_configured = true;
                state.savedWireless.ble_key_configured = true;
                document.dispatchEvent(new Event('visibilitychange'));
            }""")
            page.locator("#wireless-discard").wait_for(state="visible")
            assert page.locator("#settings-save").is_disabled()
            page.locator("#wireless-discard").click()
        else:
            page.locator("#wifi-cancel").click()
        page.wait_for_function("document.querySelector('#wifi-cancel').textContent === 'Retry clearing test'")
        assert page.locator("#wifi-panel").is_visible()
        assert page.locator("#settings-save").is_disabled()
        if conflicting:
            assert page.locator("#settings-ble").is_checked(), "failed cleanup lost the radio draft"
        page.locator("#wifi-cancel").click()
        expect(page.locator("#wifi-status")).to_contain_text("Wi-Fi test cleared")
        if conflicting:
            page.locator("#wireless-discard").click()
            page.wait_for_function("document.querySelector('#wireless-discard').hidden")
            assert not page.locator("#settings-ble").is_checked()
        for _ in range(3):
            page.evaluate("document.dispatchEvent(new Event('visibilitychange'))")
            page.wait_for_timeout(30)
        assert not page.locator("#settings-wifi").is_checked()
        assert not page.locator("#settings-ble").is_checked()
        page.locator("#settings-ble").check()
        page.locator("#ble-generate").click()
        page.locator("#settings-save").click()
        page.locator("#confirm-configuration").click()
        page.wait_for_function("window.sharedBrowserState.wirelessRequests.length === 1")
        assert page.evaluate("window.sharedBrowserState.wirelessRequests[0].board") == {
            "system_clock_mhz": 160, "sdcard_profile": 0, "radios": 2}
        print(f"{host_name}: PASS native {'local conflict discard' if conflicting else 'dependent Wi-Fi cleanup'}"
              " permits a fresh radio change")


def check_diagnostic_rows(page: Page, origin: str, host_name: str) -> None:
    """Each visible diagnostics row fills its container, including partial rows and hidden radios."""
    open_dashboard(page, origin)
    expect(page.locator("#connection-label")).to_have_text("Connected")
    page.evaluate("""() => {
        const board = window.sharedBrowserState.connected;
        board.hardware.serial_number = '50787D173E8C0000';
        Object.assign(board.wireless, {ble_enabled: true, ble_state: 'advertising'});
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#ble-state")).to_have_text("ZF-73E8C")
    expect(page.locator("#ble-state")).to_have_attribute("title", re.compile("actual name is not reported"))
    page.evaluate("""() => {
        window.sharedBrowserState.connected.wireless.ble_enabled = false;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#ble-state")).to_have_text("Disabled")
    viewport = page.viewport_size
    for width in (1440, 1280, 960, 720, 320):
        page.set_viewport_size({"width": width, "height": 900})
        for radios in (0, 1, 2):
            rows = page.evaluate("""(radios) => {
                const summary = document.querySelector('.runtime-summary');
                const wireless = ['wifi-diagnostics', 'ble-diagnostics'].map(id => document.getElementById(id));
                const hidden = wireless.map(element => element.hidden);
                wireless.forEach((element, index) => { element.hidden = index >= radios; });
                const bounds = summary.getBoundingClientRect();
                const rows = new Map();
                for (const element of summary.children) {
                    if (element.hidden) continue;
                    const rect = element.getBoundingClientRect();
                    const row = rows.get(rect.top) ?? [];
                    row.push({left: rect.left, right: rect.right});
                    rows.set(rect.top, row);
                }
                const result = [...rows.values()].map(row => ({
                    left: row[0].left - bounds.left, right: bounds.right - row.at(-1).right,
                    count: row.length, gaps: row.slice(1).map((cell, index) => cell.left - row[index].right)
                }));
                wireless.forEach((element, index) => { element.hidden = hidden[index]; });
                return result;
            }""", radios)
            for row in rows:
                assert 0 <= row["left"] <= 3 and 0 <= row["right"] <= 3, (width, radios, row)
                assert all(abs(gap - 1) < 0.5 for gap in row["gaps"]), (width, radios, row)
            if width >= 1280:
                assert [row["count"] for row in rows] == [3 + radios], (width, radios, rows)
            assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
    page.set_viewport_size(viewport)
    print(f"{host_name}: PASS diagnostics fill every row at desktop and mobile widths")


def check_accessibility_smoke(page: Page, origin: str, host_name: str) -> None:
    """Traverse native focus order, check visible focus, and exercise confirmation and clipboard refusal."""
    page.add_init_script("""
        window.confirmationCloseListeners = 0;
        const add = EventTarget.prototype.addEventListener;
        EventTarget.prototype.addEventListener = function(type, listener, options) {
            if (this.id === 'configuration-dialog' && type === 'close') window.confirmationCloseListeners++;
            return add.call(this, type, listener, options);
        };
    """)
    open_dashboard(page, origin)
    expect(page.locator("#settings-ble")).to_be_enabled()

    def check_focus() -> None:
        focus = page.evaluate("""() => {
            const element = document.activeElement;
            if (element === document.body) return {visible: true, contrasts: []};
            const rect = element.getBoundingClientRect(), style = getComputedStyle(element);
            const hit = document.elementFromPoint(rect.x + rect.width / 2, rect.y + rect.height / 2);
            const visible = rect.width > 0 && rect.height > 0 && rect.top >= -1 && rect.left >= -1
                && rect.bottom <= innerHeight + 1 && rect.right <= innerWidth + 1
                && style.outlineStyle !== 'none' && parseFloat(style.outlineWidth) > 0
                && (hit === element || element.contains(hit));
            const rgb = colour => colour.match(/[\\d.]+/g).slice(0, 3).map(Number);
            const luminance = colour => {
                const channels = rgb(colour).map(value => value / 255).map(value =>
                    value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4);
                return channels[0] * 0.2126 + channels[1] * 0.7152 + channels[2] * 0.0722;
            };
            const outline = luminance(style.outlineColor);
            const contrasts = [];
            for (let surface = element.parentElement; surface; surface = surface.parentElement) {
                const background = getComputedStyle(surface).backgroundColor;
                if (!background.endsWith(', 0)')) {
                    const value = luminance(background);
                    contrasts.push((Math.max(outline, value) + 0.05) / (Math.min(outline, value) + 0.05));
                    break;
                }
            }
            return {visible, contrasts};
        }""")
        assert focus["visible"], "Keyboard focus must have a visible outline and remain in-view and unobscured"
        assert not focus["contrasts"] or min(focus["contrasts"]) >= 3, (
            "The focus indicator must have at least 3:1 contrast against adjacent surfaces",
            focus["contrasts"],
        )

    def tab_to(selector: str, reverse: bool = False) -> None:
        for _ in range(40):
            page.keyboard.press("Shift+Tab" if reverse else "Tab")
            check_focus()
            if page.locator(selector).evaluate("(element) => element === document.activeElement"):
                return
        raise AssertionError(f"Keyboard traversal did not reach {selector}")

    tab_to("#settings-ble")
    page.keyboard.press("Space")
    tab_to("#ble-generate")
    page.keyboard.press("Enter")
    tab_to("#settings-save", reverse=True)
    page.keyboard.press("Enter")
    dialog = page.get_by_role("dialog", name="Save and reboot?")
    expect(dialog).to_be_visible()
    assert dialog.get_by_role("button", name="Cancel", exact=True).evaluate(
        "(button) => button === document.activeElement")
    check_focus()
    tab_to("#confirm-configuration")
    tab_to("#cancel-configuration", reverse=True)
    for _ in range(50):
        page.keyboard.press("Tab")
    assert page.evaluate("window.confirmationCloseListeners") == 1
    page.keyboard.press("Escape")
    expect(dialog).not_to_be_visible()
    assert page.locator("#settings-save").evaluate("(button) => button === document.activeElement")
    check_focus()
    assert page.evaluate("window.sharedBrowserState.settingsRequests.length") == 0
    print(f"{host_name}: PASS native Tab/Shift+Tab journey, visible focus, confirmation and bounded close listeners")

    page.set_viewport_size({"width": 1280, "height": 900})
    page.evaluate("document.documentElement.style.zoom = '2'")
    assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
    page.evaluate("document.documentElement.style.zoom = ''")
    page.set_viewport_size({"width": 320, "height": 800})
    assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
    tab_to("#settings-ble")
    check_focus()
    print(f"{host_name}: PASS 200-percent zoom and 320-pixel reflow")


def check_recovery_presentation(page: Page, origin: str, host_name: str) -> None:
    """Keep host-owned uncertainty actionable, accessible and visually legible."""
    open_dashboard(page, origin)
    expect(page.locator("#settings-ble")).to_be_enabled()
    normal_mark = page.locator(".status-mark").evaluate("(node) => getComputedStyle(node).backgroundColor")
    page.evaluate("""() => {
        window.sharedBrowserState.connected.command_outcome_uncertain = true;
        window.sharedBrowserState.connected.command_resync_supported = true;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).to_contain_text("previous command outcome is uncertain")
    expect(page.locator("#connection-label")).to_have_text("Connected")
    expect(page.locator("#settings-save")).to_be_disabled()
    expect(page.locator("#reboot-control")).to_be_disabled()
    expect(page.locator("#settings-save-help")).to_have_text(
        "Wait for the current operation or recovery to finish before saving or rebooting.")
    expect(page.locator("#reboot-help")).to_be_hidden()
    assert page.locator("#reboot-control").get_attribute("aria-describedby") == "settings-save-help"
    recovery = page.locator("#command-resync")
    expect(recovery).to_be_visible()
    for width, zoom in ((1280, ""), (320, ""), (1280, "2")):
        page.set_viewport_size({"width": width, "height": 900})
        page.evaluate("(zoom) => document.documentElement.style.zoom = zoom", zoom)
        bounds = recovery.evaluate("""node => {
            const rect = node.getBoundingClientRect();
            const style = getComputedStyle(node);
            return {width: rect.width, left: rect.left, right: rect.right,
                scrollWidth: node.scrollWidth, clientWidth: node.clientWidth,
                gridColumn: style.gridColumnStart, viewport: innerWidth,
                footerRight: node.parentElement.getBoundingClientRect().right};
        }""")
        assert bounds["width"] >= 80 and bounds["scrollWidth"] <= bounds["clientWidth"], bounds
        assert (bounds["gridColumn"] == "2" and bounds["left"] >= 0
                and bounds["right"] <= min(bounds["footerRight"], bounds["viewport"])), bounds
    page.evaluate("document.documentElement.style.zoom = ''")

    page.evaluate("""() => {
        window.sharedBrowserState.statusFails = true;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).to_contain_text("Status unavailable")
    expect(page.locator("#recovery-help")).to_be_visible()
    for width in (1440, 320):
        page.set_viewport_size({"width": width, "height": 900})
        guidance = page.locator("#recovery-help").evaluate("""node => {
            const rect = node.getBoundingClientRect();
            return {width: rect.width, height: rect.height, column: getComputedStyle(node).gridColumnStart};
        }""")
        assert guidance["width"] > 180 and guidance["height"] < 160 and guidance["column"] == "2", guidance
    page.evaluate("""() => {
        window.sharedBrowserState.statusFails = false;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).not_to_contain_text("Status unavailable")
    page.set_viewport_size({"width": 1440, "height": 900})

    def contrast(selector: str) -> float:
        return page.locator(selector).evaluate("""node => {
            const channel = value => {
                value /= 255;
                return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
            };
            const luminance = colour => {
                const values = colour.match(/[\\d.]+/g).slice(0, 3).map(Number);
                return values.map(channel).reduce((sum, value, index) =>
                    sum + value * [0.2126, 0.7152, 0.0722][index], 0);
            };
            const foreground = luminance(getComputedStyle(node).color);
            for (let surface = node; surface; surface = surface.parentElement) {
                const background = getComputedStyle(surface).backgroundColor;
                if (!background.endsWith(', 0)')) {
                    const backgroundLuminance = luminance(background);
                    return (Math.max(foreground, backgroundLuminance) + 0.05)
                        / (Math.min(foreground, backgroundLuminance) + 0.05);
                }
            }
            throw new Error('No opaque background found for text');
        }""")

    assert contrast("#status-message") >= 4.5, "normal status text must meet WCAG AA contrast"
    assert contrast("#memory-note") >= 4.5, "storage guidance must meet WCAG AA contrast"
    page.evaluate("""() => {
        window.sharedBrowserState.connected.error = 'A rejected operation';
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).to_contain_text("A rejected operation")
    assert contrast("#status-message") >= 4.5, "error status text must meet WCAG AA contrast"
    error_mark = page.locator(".status-line").evaluate("(node) => getComputedStyle(node.querySelector('.status-mark')).backgroundColor")
    assert normal_mark != error_mark, "the live-telemetry marker must not override an error marker"
    assert page.locator("footer.status-line").get_attribute("role") is None
    assert page.locator("#status-message").get_attribute("role") == "status"
    print(f"{host_name}: PASS host-owned recovery explanation, usable action and rendered text contrast")


def check_dirty_navigation(page: Page, origin: str, host_name: str) -> None:
    """Prevent browser reloads from silently discarding an active dashboard draft."""
    open_dashboard(page, origin)
    page.wait_for_function("() => !document.querySelector('#settings-ble').disabled")
    assert page.locator("a.brand").count() == 0, "the current-page brand must not reload the dashboard"
    clean = page.evaluate("""() => {
        const event = new Event('beforeunload', { cancelable: true });
        window.dispatchEvent(event);
        return event.defaultPrevented;
    }""")
    assert not clean, "clean dashboard state must not prompt before leaving"
    assert page.locator("#settings-dirty-indicator").count() == 0
    page.locator("#settings-ble").check()
    dirty = page.evaluate("""() => {
        const event = new Event('beforeunload', { cancelable: true });
        window.dispatchEvent(event);
        return event.defaultPrevented;
    }""")
    assert dirty, "unsaved configuration must prevent an unconfirmed unload"
    open_dashboard(page, origin)
    page.wait_for_function("() => !document.querySelector('#settings-wifi').disabled")
    page.locator("#settings-wifi").check()
    page.locator("#wifi-ssid").fill("untested-network")
    page.locator("#wifi-password").fill("not-tested")
    expect(page.locator("#settings-save")).to_be_disabled()
    page.locator("#settings-wifi").uncheck()
    expect(page.locator("#settings-note")).to_contain_text("Wireless details are a local draft")
    dialogs: list[str] = []

    def accept_before_unload(dialog) -> None:
        dialogs.append(dialog.type)
        dialog.accept()

    page.on("dialog", accept_before_unload)
    page.reload()
    page.remove_listener("dialog", accept_before_unload)
    assert dialogs == ["beforeunload"], "native reload must warn for an untested wireless draft"
    print(f"{host_name}: PASS native reload warning for untested wireless drafts")


def check_status_error_survives_local_edit(page: Page, origin: str, host_name: str) -> None:
    """Keep fetch failures visible across local renders and clear them only after a successful status read."""
    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    page.locator("#settings-wifi").check()
    page.locator("#wifi-status").evaluate("(status) => { status.textContent = 'Current dialog progress'; }")
    page.evaluate("""() => {
        window.sharedBrowserState.statusFails = true;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).to_contain_text("Status unavailable: status endpoint offline")
    expect(page.locator("#status-freshness")).to_contain_text("Last successful status fetch")
    expect(page.locator("#wifi-readiness")).to_contain_text("Board status unavailable")
    expect(page.locator("#wifi-scan")).to_be_disabled()
    expect(page.locator("#wifi-connect")).to_be_disabled()
    expect(page.locator("#wifi-status")).to_have_text("Current dialog progress")
    page.locator("#wifi-ssid").fill("untested-network")
    page.locator("#wifi-password").fill("not-tested")
    expect(page.locator("#status-message")).to_contain_text("Status unavailable: status endpoint offline")
    expect(page.locator("#connection-label")).to_have_text("Connected")
    page.evaluate("""() => {
        window.sharedBrowserState.statusFails = false;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).to_have_text("HID telemetry is live")
    expect(page.locator("#status-freshness")).to_be_hidden()
    expect(page.locator("#wifi-readiness")).to_be_hidden()
    expect(page.locator("#wifi-ssid")).to_have_value("untested-network")
    expect(page.locator("#wifi-password")).to_have_value("not-tested")
    print(f"{host_name}: PASS status failure persists through edits and clears on recovery")


def check_wireless_readiness_guidance(page: Page, origin: str, host_name: str) -> None:
    """Keep a Bluetooth radio draft through a temporary status failure."""
    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    page.locator("#settings-ble").check()
    page.evaluate("""() => {
        window.sharedBrowserState.statusFails = true;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#status-message")).to_contain_text("unavailable")
    expect(page.locator("#settings-ble")).to_be_checked()
    page.evaluate("""() => {
        window.sharedBrowserState.statusFails = false;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#settings-ble")).to_be_checked()
    print(f"{host_name}: PASS Bluetooth radio draft survives status failure")


def check_active_wifi_progress(page: Page, origin: str, host_name: str) -> None:
    """Keep the per-second connection-test progress out of the polite Wi-Fi status region."""
    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    page.locator("#settings-wifi").check()
    page.evaluate("""() => {
        const request = window.fetch;
        window.resumeWirelessTest = null;
        window.fetch = (input, options) => {
            if (new URL(input, document.baseURI).pathname !== '/api/wireless/test')
                return request(input, options);
            return new Promise(resolve => {
                window.resumeWirelessTest = () => request(input, options).then(resolve);
            });
        };
    }""")
    page.locator("#wifi-ssid").fill("progress-network")
    page.locator("#wifi-connect").click()
    page.wait_for_function("() => document.querySelector('#wifi-status').textContent.includes('Testing')")
    initial_status = page.locator("#wifi-status").inner_text()
    initial_progress = page.locator("#wifi-progress").inner_text()
    page.evaluate("""() => {
        const status = document.querySelector('#wifi-status');
        window.progressStatusMutations = 0;
        window.progressStatusObserver = new MutationObserver(records => {
            window.progressStatusMutations += records.length;
        });
        window.progressStatusObserver.observe(status, {subtree: true, childList: true, characterData: true});
    }""")
    page.wait_for_timeout(2200)
    mutations = page.evaluate("""() => {
        window.progressStatusObserver.disconnect();
        return window.progressStatusMutations;
    }""")
    assert mutations == 0 and page.locator("#wifi-status").inner_text() == initial_status, (
        f"{host_name}: active test changed the polite status region {mutations} times")
    assert page.locator("#wifi-progress").inner_text() != initial_progress
    assert page.locator("#wifi-progress").get_attribute("aria-live") == "off"
    expect(page.locator("#wifi-readiness")).to_be_hidden()
    page.evaluate("window.resumeWirelessTest()")
    expect(page.locator("#wifi-status")).to_contain_text("Connected to")
    print(f"{host_name}: PASS active Wi-Fi progress does not repeatedly announce")


def confirmation_description(page: Page) -> str:
    """Read Chromium's computed dialog description; use referenced visible text in other engines."""
    create_session = getattr(page.context, "new_cdp_session", None)
    if create_session is not None:
        session = create_session(page)
        try:
            nodes = session.send("Accessibility.getFullAXTree")["nodes"]
            dialog = next(node for node in nodes
                          if node.get("role", {}).get("value") == "dialog"
                          and node.get("name", {}).get("value") == "Save and reboot?")
            return dialog.get("description", {}).get("value", "")
        finally:
            session.detach()
    return page.locator("#configuration-dialog").evaluate("""dialog =>
        (dialog.getAttribute('aria-describedby') ?? '').split(/\\s+/)
            .map(id => document.getElementById(id))
            .filter(node => node && !node.hidden)
            .map(node => node.innerText)
            .join(' ')""")


def check_hidden_display_and_responsive_confirmation(page: Page, origin: str, host_name: str) -> None:
    """Verify hidden optional controls stay hidden and confirmations remain reachable on narrow displays."""
    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    hidden = page.evaluate("""() => ['#msc-controls', '#configuration-wireless-row'].map(selector => {
        const element = document.querySelector(selector);
        return element.hidden && getComputedStyle(element).display === 'none';
    })""")
    assert all(hidden), f"{host_name}: a hidden optional control still occupies layout"

    boundary = page.locator("#wifi-password").evaluate("""node => {
        const values = getComputedStyle(node).borderTopColor.match(/[\\d.]+/g).slice(0, 3).map(Number);
        const luminance = values.map(value => {
            value /= 255;
            return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
        }).reduce((sum, value, index) => sum + value * [0.2126, 0.7152, 0.0722][index], 0);
        return (1.05) / (luminance + 0.05);
    }""")
    assert boundary >= 3, f"{host_name}: wireless form border contrast is only {boundary:.2f}:1"
    page.set_viewport_size({"width": 320, "height": 600})
    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    radio_controls = page.evaluate("""() => ['wifi', 'ble'].map(radio => {
        const select = document.querySelector('#settings-' + radio).getBoundingClientRect();
        return {left: select.left, right: select.right, viewport: innerWidth};
    })""")
    assert all(0 <= row["left"] < row["right"] <= row["viewport"] for row in radio_controls), radio_controls
    page.locator("#settings-ble").check()
    page.locator("#ble-generate").click()
    page.locator("#settings-save").click()
    dialog = page.locator("#configuration-dialog")
    expect(dialog).to_be_visible()
    description = confirmation_description(page)
    assert "Disabled wireless settings" not in description, description
    assert "not encrypted" in description, description
    dimensions = dialog.evaluate("""dialog => {
        const rect = dialog.getBoundingClientRect();
        return {top: rect.top, bottom: rect.bottom, height: rect.height, scrollHeight: dialog.scrollHeight};
    }""")
    assert 0 <= dimensions["top"] and dimensions["bottom"] <= 600, (
        f"{host_name}: confirmation extends outside the viewport: {dimensions}")
    assert dimensions["scrollHeight"] <= 600, (
        f"{host_name}: unchanged wireless details make the confirmation unnecessarily scroll: {dimensions}")
    page.locator("#confirm-configuration").scroll_into_view_if_needed()
    expect(page.locator("#confirm-configuration")).to_be_visible()
    page.locator("#cancel-configuration").click()

    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    page.locator("#settings-wifi").check()
    page.locator("#wifi-ssid").fill("review-network")
    page.locator("#wifi-password").fill("review-passphrase")
    page.locator("#wifi-connect").click()
    expect(page.locator("#wifi-status")).to_contain_text("Connected to")
    page.locator("#settings-save").click()
    description = confirmation_description(page)
    assert "review-network" in description and "not encrypted" in description, description
    assert "Disabled wireless settings" not in description, description
    page.keyboard.press("Escape")

    page.set_viewport_size({"width": 1280, "height": 800})
    print(f"{host_name}: PASS hidden controls and narrow-screen confirmation")


def check_live_region_updates_are_stable(page: Page, origin: str, host_name: str) -> None:
    """Avoid replacing unchanged text in the polite live regions during normal polling."""
    open_dashboard(page, origin)
    page.wait_for_function("() => window.sharedBrowserState.statusReads > 0")
    before = page.evaluate("""() => {
        const regions = ['#status-message', '#settings-note'].map(selector =>
            document.querySelector(selector));
        window.liveRegionMutations = 0;
        window.liveRegionObserver = new MutationObserver(records => {
            window.liveRegionMutations += records.length;
        });
        for (const region of regions)
            window.liveRegionObserver.observe(region, {subtree: true, childList: true, characterData: true});
        return window.sharedBrowserState.statusReads;
    }""")
    page.evaluate("document.dispatchEvent(new Event('visibilitychange'))")
    page.wait_for_function("(reads) => window.sharedBrowserState.statusReads > reads", arg=before)
    page.wait_for_timeout(20)
    mutations = page.evaluate("""() => {
        window.liveRegionObserver.disconnect();
        return window.liveRegionMutations;
    }""")
    assert mutations == 0, f"unchanged live-region text caused {mutations} DOM mutations"
    print(f"{host_name}: PASS unchanged live regions are not rewritten during polling")


def check_partial_diagnostics(page: Page, origin: str, host_name: str) -> None:
    """Prove optional diagnostic failures do not invent observed states or discard the settings draft."""
    open_dashboard(page, origin)
    expect(page.locator("#settings-ble")).to_be_enabled()
    page.locator("#settings-ble").check()
    page.locator("#ble-generate").click()
    page.evaluate("""() => {
        const state = window.sharedBrowserState.connected;
        state.runtime.cdc_open = 'invalid';
        state.hardware.product_name = {};
        delete state.hardware.board_model;
        state.board_configuration.monitor_uart_index = 'invalid';
        state.board_configuration.monitor_uart_tx_gpio = -1;
        state.board_configuration.monitor_uart_rx_gpio = 255;
        state.board_configuration.storage_gpios = [0, 255];
        state.board_configuration.reset_cause = 'invalid';
    }""")
    expect(page.locator("#status-message")).to_contain_text("runtime.cdc_open")
    expect(page.locator("#product-name")).to_have_text("--")
    expect(page.locator("#board-model")).to_have_text("--")
    expect(page.locator("#board-mcu")).to_have_text("ESP32-S3")
    expect(page.locator("#board-uart-title")).to_have_text("Monitor UART")
    expect(page.locator("#board-uart td").nth(0)).to_have_text("--")
    expect(page.locator("#board-uart td").nth(1)).to_have_text("Unassigned")
    expect(page.locator("#board-storage-pins td").nth(0)).to_have_text("GPIO0")
    expect(page.locator("#board-storage-pins td").nth(1)).to_have_text("Unassigned")
    expect(page.locator("#board-storage-pins td").nth(2)).to_have_text("--")
    expect(page.locator("#board-reset-cause")).to_have_text("--")
    expect(page.locator("#settings-ble")).to_be_checked()
    expect(page.locator("#reboot-control")).to_be_enabled()
    expect(page.locator("#settings-save")).to_be_enabled()
    page.evaluate("""() => {
        const state = window.sharedBrowserState.connected;
        state.runtime.cdc_open = false;
        state.board_configuration.monitor_uart_index = 0;
        state.board_configuration.monitor_uart_tx_gpio = 0;
        state.board_configuration.reset_cause = 0;
    }""")
    expect(page.locator("#board-uart-title")).to_have_text("Monitor UART0")
    expect(page.locator("#board-uart td").nth(0)).to_have_text("GPIO0")
    expect(page.locator("#board-reset-cause")).to_have_text("Unknown")
    print(f"{host_name}: PASS unknown/false/sentinel diagnostics preserve valid commands and settings drafts")


def check_msc_handoff(page: Page, origin: str, host_name: str) -> None:
    """Exercise explicit ownership controls and detected-only storage using synthetic status snapshots."""
    open_dashboard(page, origin)
    page.evaluate("""() => {
        const board = window.sharedBrowserState.connected;
        board.board_configuration.board_flags = 0x45;
        board.board_configuration.card_detect_gpio = 8;
        Object.assign(board.memory, { configured: true, sample_valid: true, initialized: true,
            presence_known: true, present: true, filesystem_format: 'fat32' });
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    toggle = page.locator("#msc-toggle")
    dialog = page.locator("#msc-dialog")
    expect(page.locator("#msc-help")).to_have_text("Firmware does not support USB storage handoff.")
    expect(toggle).to_be_disabled()
    page.evaluate("""() => {
        window.sharedBrowserState.connected.hardware.capabilities |= 64;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(toggle).to_be_enabled()
    expect(toggle).to_have_text("Enable USB drive")
    for update in ("board.storage_stale = true", "board.memory.msc.transition_pending = true"):
        page.evaluate(f"""() => {{
            const board = window.sharedBrowserState.connected;
            {update};
            document.dispatchEvent(new Event('visibilitychange'));
        }}""")
        expect(toggle).to_be_disabled()
        expect(toggle).to_have_text("USB drive")
        page.evaluate("""() => {
            const board = window.sharedBrowserState.connected;
            board.storage_stale = false;
            board.memory.msc.transition_pending = false;
            document.dispatchEvent(new Event('visibilitychange'));
        }""")
        expect(toggle).to_be_enabled()
    assert page.evaluate("window.sharedBrowserState.mscRequests.length") == 0
    toggle.click()
    expect(dialog).to_be_visible()
    page.keyboard.press("Escape")
    expect(dialog).not_to_be_visible()
    assert page.evaluate("window.sharedBrowserState.mscRequests.length") == 0
    toggle.click()
    page.locator("#confirm-msc").click()
    expect(toggle).to_have_text("Return to firmware")
    expect(toggle).to_be_enabled()
    toggle.click()
    expect(page.locator("#msc-warning")).to_contain_text("Safely eject")
    expect(page.locator("#confirm-msc")).to_have_text("I have safely ejected")
    page.locator("#confirm-msc").click()
    expect(toggle).to_have_text("Enable USB drive")
    expect(toggle).to_be_enabled()
    assert page.evaluate("window.sharedBrowserState.mscRequests") == [
        {"enabled": True, "confirm_ejected": False},
        {"enabled": False, "confirm_ejected": True},
    ]
    section = page.locator('section[aria-labelledby="memory-title"]')
    page.evaluate("""() => Object.assign(window.sharedBrowserState.connected.memory,
        { sample_valid: true, initialized: false, present: false })""")
    expect(section).to_be_hidden()
    page.evaluate("""() => Object.assign(window.sharedBrowserState.connected.memory,
        { sample_valid: true, initialized: true, present: true })""")
    expect(section).to_be_visible()
    expect(toggle).to_be_enabled()
    assert page.evaluate("window.sharedBrowserState.mscRequests.length") == 2
    print(f"{host_name}: PASS MSC confirmation, Escape, returned ownership and replacement without re-export")


def check_identity_details(browser: Browser, page: Page, origin: str, host_name: str) -> None:
    """Align identity values and expose device and storage details by mouse, keyboard and touch."""
    open_dashboard(page, origin)
    page.wait_for_function("document.querySelector('#product-name').textContent.includes('ZephyrForge')")
    page.evaluate("""() => {
        Object.assign(window.sharedBrowserState.connected.memory, {
            configured: true, sample_valid: true, present: true, initialized: true, bus_clock_hz: 40000000,
            manufacturer: {id: 3, product_name: 'SR64G', product_revision: '8.6',
                manufacture_year: 2022, manufacture_month: 11}
        });
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#memory-manufacturer")).to_have_text("SanDisk (0x03)")
    expect(page.locator("#memory-speed")).to_have_text("40 MHz")
    assert page.locator('section[aria-labelledby="memory-title"] #memory-speed').count() == 1
    assert page.locator(".runtime-summary #memory-speed").count() == 0
    expect(page.locator("#memory-product")).to_have_text("SR64G rev 8.6 · 2022-11")
    assert page.locator(".identity > .metric").count() == 5
    page.set_viewport_size({"width": 1440, "height": 900})
    tops = page.locator(".identity strong").evaluate_all(
        "(nodes) => nodes.map(node => node.getBoundingClientRect().top)")
    assert max(tops) - min(tops) <= 1, tops
    for identity in ("product-information", "system-clock-information", "module-memory",
                     "storage-manufacturer-information"):
        page.set_viewport_size({"width": 1440, "height": 900})
        details = page.locator(f"#{identity} .identity-popover")
        summary = page.locator(f"#{identity} > summary")
        page.mouse.move(0, 0)
        expect(details).to_be_hidden()
        summary.hover()
        expect(details).to_be_visible()
        if identity == "product-information":
            expect(page.locator("#board-model")).to_contain_text("ESP32-S3")
            expect(page.locator("#board-mcu")).to_have_text("ESP32-S3")
            assert page.locator("#board-mcu").evaluate(
                "(node) => node.getBoundingClientRect().top"
                " > document.querySelector('#board-model').getBoundingClientRect().bottom")
        if identity == "system-clock-information":
            expect(page.locator("#board-reset-cause")).to_have_text("--")
            page.evaluate("""() => {
                window.sharedBrowserState.connected.board_configuration.reset_cause = 2;
                document.dispatchEvent(new Event('visibilitychange'));
            }""")
            expect(page.locator("#board-reset-cause")).to_have_text("Watchdog")
        details.hover()
        expect(details).to_be_visible()
        page.mouse.move(0, 0)
        expect(details).to_be_hidden()
        summary.focus()
        page.keyboard.press("Tab")
        page.keyboard.press("Shift+Tab")
        expect(details).to_be_visible()
        summary.press("Escape")
        expect(details).to_be_hidden()
        summary.press("Enter")
        expect(details).to_be_visible()
        summary.press("Enter")
        expect(details).to_be_hidden()
        for width in (1440, 1280, 1024, 961, 960, 720, 320):
            page.set_viewport_size({"width": width, "height": 900})
            summary.press("Enter")
            expect(details).to_be_visible()
            assert details.evaluate("(node) => node.getBoundingClientRect().left >= 0"
                                    " && node.getBoundingClientRect().right <= innerWidth")
            assert page.evaluate("document.documentElement.scrollWidth <= document.documentElement.clientWidth")
            if identity == "storage-manufacturer-information":
                order = page.locator('section[aria-labelledby="memory-title"] .runtime-grid > div').evaluate_all(
                    """nodes => nodes.map(node => {
                        const rect = node.getBoundingClientRect();
                        return {id: node.querySelector(':scope > dd').id, top: rect.top, left: rect.left};
                    }).sort((a, b) => a.top - b.top || a.left - b.left).map(node => node.id)""")
                assert order == ["memory-state", "memory-manufacturer", "memory-speed", "memory-size",
                                 "memory-filesystem", "memory-serial"], (width, order)
            summary.press("Escape")
            summary.press("Tab")
            summary.hover()
            details.hover()
            expect(details).to_be_visible()
            page.mouse.move(0, 0)
            expect(details).to_be_hidden()
            summary.press("Escape")
    page.set_viewport_size({"width": 1440, "height": 900})
    page.locator("#product-information > summary").hover()
    page.locator("#module-memory > summary").hover()
    expect(page.locator("#product-information .identity-popover")).to_be_hidden()
    expect(page.locator("#module-memory .identity-popover")).to_be_visible()
    with browser.new_context(has_touch=True, viewport={"width": 320, "height": 800}) as context:
        touch = context.new_page()
        touch.add_init_script(MOCK)
        touch.goto(origin)
        touch.wait_for_function("document.querySelector('#product-name').textContent.includes('ZephyrForge')")
        touch.evaluate("""() => {
            Object.assign(window.sharedBrowserState.connected.memory,
                {configured: true, sample_valid: true, initialized: true, present: true});
            document.dispatchEvent(new Event('visibilitychange'));
        }""")
        expect(touch.locator("#memory-manufacturer")).to_be_visible()
        for identity in ("product-information", "system-clock-information", "module-memory",
                         "storage-manufacturer-information"):
            touch.locator(f"#{identity} > summary").tap()
            expect(touch.locator(f"#{identity} .identity-popover")).to_be_visible()
            touch.locator(f"#{identity} > summary").tap()
            expect(touch.locator(f"#{identity} .identity-popover")).to_be_hidden()
    print(f"{host_name}: PASS aligned identity and responsive device and storage details")


def check_benchmark_dialog(page: Page, origin: str, host_name: str) -> None:
    """Exercise progress presentation and responsive layout with simulated reports only."""
    open_dashboard(page, origin)
    page.locator("#settings-dialog").evaluate("(dialog) => dialog.close()")
    page.evaluate("""() => {
        const state = window.sharedBrowserState.connected;
        state.hardware.capabilities |= 32;
        state.self_test = {
            sequence: 2, active: true, state: 'writing', target_bytes: 33554432,
            written_bytes: 16777216, read_bytes: 0, progress_percent: 25,
            write_bytes_per_second: 2097152, read_bytes_per_second: null, mismatch_count: 0
        };
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    page.wait_for_function("!document.querySelector('#storage-open').disabled")
    opener = page.get_by_role("button", name="Storage: open storage benchmark")
    icon = opener.locator("svg")
    expect(icon).to_be_visible()
    assert icon.get_attribute("aria-hidden") == "true"
    icon.click()
    dialog = page.locator("#benchmark-dialog")
    expect(dialog).to_be_visible()
    expect(page.locator("#benchmark-state")).to_have_text("Writing")
    expect(page.locator("#benchmark-write")).to_have_text("2.00 MiB/s")
    expect(page.locator("#benchmark-percent")).to_have_text("25.0%")
    expect(page.locator("#benchmark-start")).to_be_disabled()
    expect(page.locator("#benchmark-cancel")).to_be_enabled()
    assert page.locator("#benchmark-progress").evaluate("(progress) => progress.value") == 25
    for width in (1280, 320):
        page.set_viewport_size({"width": width, "height": 800})
        bounds = dialog.evaluate("""dialog => ({
            left: dialog.getBoundingClientRect().left, right: dialog.getBoundingClientRect().right,
            width: innerWidth, scroll: dialog.scrollWidth, client: dialog.clientWidth
        })""")
        assert bounds["left"] >= 0 and bounds["right"] <= bounds["width"], bounds
        assert bounds["scroll"] <= bounds["client"], bounds
        controls = page.locator(".benchmark-controls").evaluate("""container => {
            const rects = [...container.querySelectorAll('input, button')].map(element => {
                const r = element.getBoundingClientRect();
                return {left: r.left, right: r.right, top: r.top, bottom: r.bottom};
            });
            return {rects, left: container.getBoundingClientRect().left, right: container.getBoundingClientRect().right};
        }""")
        for index, rect in enumerate(controls["rects"]):
            assert controls["left"] <= rect["left"] < rect["right"] <= controls["right"], controls
            for other in controls["rects"][index + 1:]:
                assert (rect["right"] <= other["left"] or other["right"] <= rect["left"]
                        or rect["bottom"] <= other["top"] or other["bottom"] <= rect["top"]), controls
    page.evaluate("""() => {
        Object.assign(window.sharedBrowserState.connected.self_test, {
            active: false, state: 'passed', written_bytes: 33554432, read_bytes: 33554432,
            progress_percent: 100, read_bytes_per_second: 1048576
        });
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#benchmark-start")).to_be_enabled()
    expect(page.locator("#benchmark-cancel")).to_be_disabled()
    expect(page.locator("#benchmark-help")).to_be_hidden()
    page.evaluate("""() => {
        window.sharedBrowserState.connected.self_test_stale = true;
        document.dispatchEvent(new Event('visibilitychange'));
    }""")
    expect(page.locator("#benchmark-state")).to_have_text("Waiting for fresh status")
    expect(page.locator("#benchmark-write")).to_have_text("--")
    assert page.locator("#benchmark-progress").evaluate("(progress) => !progress.hasAttribute('value')")
    page.locator("#benchmark-close").click()
    expect(dialog).not_to_be_visible()
    print(f"{host_name}: PASS benchmark progress, stale status and responsive dialog")


def main() -> None:
    """Fail on incomplete checks, assertion failures, page errors, or missing hosting assets."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--browser", nargs="+", choices=("chromium", "firefox", "webkit"), default=["chromium"])
    args = parser.parse_args()
    subprocess.run(["dotnet", "build", str(ROOT / "host/dotnet/ZephyrForge/ZephyrForge.csproj"), "--nologo"],
                   check=True)
    with sync_playwright() as playwright:
        for engine in args.browser:
            browser = getattr(playwright, engine).launch()
            try:
                for name, host in (("Python", python_host), (".NET", dotnet_host)):
                    label = f"{engine}/{name}"
                    with host() as origin, browser.new_context(viewport={"width": 360, "height": 800}) as context:
                        page = context.new_page()
                        errors: list[str] = []
                        page.on("pageerror", lambda error: errors.append(str(error)))
                        page.add_init_script(MOCK)
                        page.route("**/__browser_checks__.mjs", lambda route: route.fulfill(
                            status=200, content_type="text/javascript", body=CHECKS))
                        response = open_dashboard(page, origin)
                        assert response.status == 200
                        assert "script-src 'self'" in response.headers["content-security-policy"]
                        assert name in page.locator(".brand-copy").inner_text()
                        reports = page.evaluate("""async () => {
                            globalThis.sharedBrowserHosted = true;
                            await import('/__browser_checks__.mjs');
                            return globalThis.sharedBrowserResults;
                        }""")
                        for report in reports:
                            print(f"{label}: {'FAIL' if report['error'] else 'PASS'} {report['name']}"
                                  + (f": {report['error']}" if report["error"] else ""))
                        assert len(reports) == 15 and not any(report["error"] for report in reports) and not errors, errors
                        check_dashboard_layout(page, origin, label)
                        check_wireless_dialogs(page, origin, label)
                        check_configuration_layout(page, origin, label)
                        check_native_drafts(page, origin, label)
                        check_native_transitions(page, origin, label)
                        check_diagnostic_rows(page, origin, label)
                        check_accessibility_smoke(page, origin, label)
                        check_partial_diagnostics(page, origin, label)
                        check_msc_handoff(page, origin, label)
                        check_benchmark_dialog(page, origin, label)
                        check_identity_details(browser, page, origin, label)
                        check_dirty_navigation(page, origin, label)
                        check_status_error_survives_local_edit(page, origin, label)
                        check_wireless_readiness_guidance(page, origin, label)
                        check_active_wifi_progress(page, origin, label)
                        check_hidden_display_and_responsive_confirmation(page, origin, label)
                        check_live_region_updates_are_stable(page, origin, label)
                        check_recovery_presentation(page, origin, label)
                        assert page.request.get(f"{origin}/console").status == 404
                        assert not errors, errors
            finally:
                browser.close()


if __name__ == "__main__":
    main()

# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

"""The reminder to look for a new firmware: 7 days after the install, 7 days
later, then every 14 days."""

import time

import pytest
from pebble_harness.ui import Button

pytestmark = pytest.mark.integration_boards("qemu_pebble/m33", "getafix@dvt2")

POPUP = "Update Reminder"
DAY_S = 24 * 3600
#: The light has to go off first
DUE_S = 60.0
CLOSE_S = 10.0


def test_update_reminder(ui):
    now = time.time()

    def poll():
        # A jump to another minute counts as one, and the watch looks every 10
        nonlocal now
        now += 61
        ui.set_time(now)
        return ui.modal_stack() == [POPUP]

    def wait_for_popup():
        deadline = time.monotonic() + DUE_S
        while not poll():
            assert time.monotonic() < deadline, "no popup"

    def close():
        # The first press only wakes the watch
        deadline = time.monotonic() + CLOSE_S
        while ui.modal_stack():
            assert time.monotonic() < deadline, "the popup did not close"
            ui.press(Button.BACK)
            time.sleep(1)

    try:
        for days in (7, 7, 14, 14):
            assert not any(poll() for _ in range(12))
            now += (days - 1) * DAY_S
            assert not any(poll() for _ in range(12))
            now += DAY_S
            wait_for_popup()
            close()
    finally:
        ui.set_time(time.time())

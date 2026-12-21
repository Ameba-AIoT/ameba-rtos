import threading
import time

import serial


class JigSession:
    """State shared by all port workers of one continuous (JIG) download session.

    The JIG state is read from the CTS line: asserted means the JIG is pressed.
    Every worker watches the CTS of its own port.
    """

    POLL_INTERVAL_S = 0.02
    OPEN_RETRY_INTERVAL_S = 0.5

    def __init__(self, start_delay_s=0.5, debounce_s=0.1):
        self.start_delay_s = max(0.0, start_delay_s)
        # Measured in elapsed time rather than in samples: on Windows a 20 ms wait
        # can take up to ~31 ms, which would stretch a sample-count debounce.
        self.debounce_s = max(0.0, debounce_s)
        self._stop_event = threading.Event()

    def stop(self):
        self._stop_event.set()

    def is_stopped(self):
        return self._stop_event.is_set()

    def wait(self, seconds):
        self._stop_event.wait(seconds)


class JigPortMonitor:
    """Watches the JIG state for one port and drives its RTS line.

    RTS asserted (pyserial ``rts = True``) drives the pin low. On the JIG, RTS is
    wired to the device's LOGUART TX, which holds that pin low while the device
    boots so it enters download mode. DTR is never driven.

    Each cycle: CTS asserted and debounced, RTS asserted by hand_over(), the
    start delay, the download, then RTS released by release_rts() (or by close()
    when the session ends). To keep RTS low during the download the port is
    never closed between cycles; hand_over() passes the open port to the
    download engine instead.
    """

    def __init__(self, port, session, logger):
        self.port = port
        self.session = session
        self.logger = logger
        self._serial = None
        self._rts = False  # RTS asserted
        self._open_error_logged = False

    def wait_press(self):
        """Block until the JIG is pressed, i.e. CTS stays asserted for the
        debounce time; return False if the session is stopped."""
        session = self.session
        asserted_at = None
        while not session.is_stopped():
            cts = self._read_cts()
            if cts is None:
                asserted_at = None
                session.wait(session.OPEN_RETRY_INTERVAL_S)
                continue
            now = time.monotonic()
            if not cts:
                asserted_at = None
            elif asserted_at is None:
                asserted_at = now
            if asserted_at is not None and now - asserted_at >= session.debounce_s:
                self.logger.debug(f"JIG: press confirmed {(now - asserted_at) * 1000:.0f} ms "
                                  f"after CTS asserted")
                return True
            session.wait(session.POLL_INTERVAL_S)
        return False

    def wait_release(self):
        """Block until the JIG is released; return False if the session is stopped."""
        session = self.session
        released_at = None
        while not session.is_stopped():
            cts = self._read_cts()
            if cts is None:
                released_at = None
                session.wait(session.OPEN_RETRY_INTERVAL_S)
                continue
            now = time.monotonic()
            if cts:
                released_at = None
            elif released_at is None:
                released_at = now
            if released_at is not None and now - released_at >= session.debounce_s:
                return True
            session.wait(session.POLL_INTERVAL_S)
        return False

    def hand_over(self):
        """Assert RTS, wait the start delay, then return the open port, RTS still
        asserted, for the download engine to use; None if RTS cannot be asserted.

        The port stays owned by the monitor: the engine must not close it, so RTS
        is not released during the download.

        A stop request ends the start delay at once: the caller checks
        session.is_stopped() before downloading.
        """
        if not self._open() or not self._assert_rts():
            return None
        if self.session.start_delay_s > 0:
            self.session.wait(self.session.start_delay_s)
        return self._serial

    def release_rts(self):
        """Drive RTS high again after the download; the next hand_over() asserts it."""
        if not self._rts:
            return
        self._rts = False
        if self._serial is None:
            return
        try:
            self._serial.rts = False
            self.logger.debug("JIG: RTS released")
        except (serial.SerialException, OSError) as err:
            # Closing the port releases RTS as well.
            self.logger.warning(f"JIG: release RTS of {self.port} failed: {err}")
            self._close_port()

    def close(self):
        """Close the port, which releases RTS; called when the session ends."""
        self._close_port()
        self._rts = False

    def _close_port(self):
        if self._serial is not None:
            try:
                self._serial.close()
            except (serial.SerialException, OSError) as err:
                self.logger.debug(f"JIG: close {self.port} failed: {err}")
            self._serial = None

    def _open(self):
        if self._serial is not None:
            return True
        port = serial.Serial()
        port.port = self.port
        port.baudrate = 115200
        port.dtr = False
        port.rts = False
        try:
            port.open()
        except (serial.SerialException, OSError, ValueError) as err:
            if not self._open_error_logged:
                self.logger.warning(f"JIG: open {self.port} failed: {err}")
                self._open_error_logged = True
            return False
        self._open_error_logged = False
        self._serial = port
        self._rts = False
        return True

    def _read_cts(self):
        if not self._open():
            return None
        try:
            return bool(self._serial.cts)
        except (serial.SerialException, OSError) as err:
            self.logger.warning(f"JIG: read CTS of {self.port} failed: {err}")
            self._close_port()
            return None

    def _assert_rts(self):
        """Assert RTS on the open port; return False if it failed."""
        if self._rts:
            return True
        try:
            self._serial.rts = True
            self._rts = True
            self.logger.debug("JIG: RTS asserted")
            return True
        except (serial.SerialException, OSError) as err:
            self.logger.warning(f"JIG: set RTS of {self.port} failed: {err}")
            self._close_port()
            return False

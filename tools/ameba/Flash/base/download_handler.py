#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0

from serial.tools.list_ports import comports
import hashlib
import os
import serial
import struct
import serial.tools.list_ports
import sys
try:
    from .usb_cdc_port import UsbCdcSerial
except ImportError:
    UsbCdcSerial = None
from copy import deepcopy
from datetime import datetime

from .rom_handler import *
from .floader_handler import *
from .flash_utils import *
from .device_profile import *
from .json_utils import *
from .rt_settings import *
from .spic_addr_mode import *
from .memory_info import *
from .config_utils import *
from .boot_flash_type_config import *
from .manifest_parser import build_rsip_meta, ENC_MODE_NONE as RSIP_ENC_MODE_NONE
from typing import Optional, Dict, Any
from pathlib import Path

current_script_path = Path(__file__).resolve().parent

# Define possible target paths
_possible_paths = [
    current_script_path.parents[1] / 'RemoteService',
    *(p / 'tools/ameba/RemoteService' for p in current_script_path.parents)
]

# Find the first existing path, default to the first one if none found
remote_service_path = next((p for p in _possible_paths if p.exists()), _possible_paths[0])

RemoteSerial = None

if remote_service_path.exists():
    sys.path.insert(0, str(remote_service_path))

    try:
        from remote_serial import RemoteSerial
    except ImportError as e:
        RemoteSerial = None
        print(f"error: RemoteSerial ImportError: ", str(e))
    except Exception as e:
        RemoteSerial = None
        print(f"error: RemoteSerial ImportException: ", str(e))

_RTK_USB_VID = "0BDA"

CmdEsc = b'\x1b\r\n'
CmdSetBackupRegister = bytes("EW 0x480003C0 0x200\r\n", encoding="utf-8")
CmdResetIntoDownloadMode = bytes("reboot uartburn\r\n", encoding="utf-8")
CmdEnter = b'\r\n'

# APP mode probe: the APP shell answers Enter with the '#' prompt within a few ms, the ROM
# download mode sends NAK every 50ms
APP_PROBE_TIMEOUT_IN_SECONDS = 0.1
APP_SHELL_PROMPT = ord('#')
# BAUDSET response timeout right after a ROM NAK, see Ameba.handshake_on_rom_nak(). Most ROMs
# answer at once (50ms NAK period), the AmebaLite ROM (115200 handshake) answers 100ms later: a
# shorter timeout resends BAUDSET, the ROM gets two and NAKs the first STX
ROM_NAK_BAUDSET_TIMEOUT_IN_SECONDS = 0.2

# USB port reopen after the floader boot: poll interval, and the time allowed on top of
# the boot delay (the former fixed delay was followed by 10 open retries 100ms apart)
USB_REOPEN_INTERVAL_IN_SECONDS = 0.02
USB_REOPEN_EXTRA_TIMEOUT_IN_SECONDS = 1.0
# RemoteSerial.read_wait() slice, so that a cancel is still seen while waiting a long response
REMOTE_READ_WAIT_SLICE_IN_SECONDS = 0.1

# Boot guard burn: bytes at the NOR flash start address kept 0xFF until all other
# data is written (the 8B FlashCalibPattern the ROM checks)
HEADER_DEFER_LEN_NOR = 8

# AutoFlashTypeDetect: SENSE timeout after the CONFIG request, the flashloader re-probes
# the other flash type and restores the ROM one on failure (NAND busy timeout ~500ms each)
AUTO_DETECT_FLASH_TYPE_TIMEOUT_IN_SECONDS = 3

OtpSpicAddrModeAddr = 0x02
OtpSpicAddrModeMask = 0x02
OtpSpicAddrModePos = 1
OtpSpicAddrMode4Byte = (1 << OtpSpicAddrModePos)
OtpSpicAddrMode3Byte = (0 << OtpSpicAddrModePos)

OtpSpicAddrModeAddrForAmebaD = 0x0E
OtpSpicAddrModeMaskForAmebaD = 0x40
OtpSpicAddrModePosForAmebaD = 6
OtpSpicAddrMode4ByteForAmebaD = (1 << OtpSpicAddrModePosForAmebaD)
OtpSpicAddrMode3ByteForAmebaD = (0 << OtpSpicAddrModePosForAmebaD)

# Physical-OTP security enable bits (permanent). Mirrors atcmd_secure.h:
# OTP_SEC_EN / RSIP_EN_PHY_BIT / SBOOT_EN_PHY_BIT. The device treats a bit
# value of 0 as "enabled" (SYSCFG_OTP_RSIPEn/SBootEn test !(reg & bit)), and
# physical OTP can only be programmed 1->0, so enabling is irreversible.
OtpSecEnAddr = 0x368
OtpRsipEnPhyBit = 2
OtpSbootEnPhyBit = 3


class Ameba(object):
    def __init__(self,
                 profile: RtkDeviceProfile,
                 serial_port: serial.Serial,
                 baudrate: int,
                 image_path: str,
                 setting: RtSettings,
                 logger,
                 download_img_info=None,
                 chip_erase=False,
                 memory_type=None,
                 erase_info=None,
                 remote_server: Optional[str] = None,
                 remote_port: Optional[int] = None,
                 remote_password: Optional[str] = None,
                 close_tcp_on_cleanup: bool = False,
                 cancel_event=None,
                 opened_serial_port=None):
        self.logger = logger
        self.setting = setting
        self.profile_info = profile
        self.serial_port = None
        self.serial_port_name = serial_port
        # An already opened local serial port owned by the caller (e.g. the GUI JIG
        # monitor keeping RTS asserted): used as is and never closed here.
        self.external_serial_port = opened_serial_port
        self.remote_server = remote_server
        self.remote_port = remote_port
        self.remote_password = remote_password
        self.close_tcp_on_cleanup = close_tcp_on_cleanup
        self.cancel_event = cancel_event
        # An opened port is a local UART: the GUI JIG mode does not support USB download
        self.is_usb = self.is_realtek_usb() if not (remote_server or opened_serial_port) else False
        # Remote port: USB or UART is only known from the VID the server reports on open
        self.port_type_known = not remote_server
        self.probe_got_rom_nak = False
        self.usb_port_info = self.libusb_port_info() if self.is_usb else None
        self.initial_serial_port()
        self.baudrate = baudrate
        self.image_path = image_path
        self.download_img_info = download_img_info
        self.chip_erase = chip_erase
        # Session type known before connecting: MemoryInfo.PARTITION_TYPE_RAM for a RAM
        # session, MemoryInfo.PARTITION_TYPE_FLASH otherwise. Whether the flash is NOR or
        # NAND is only known from the device (QUERY), see device_flash_type().
        self.memory_type = memory_type
        self.device_info = None
        # erase_info: profile address and partition type; resolve_erase_info() converts it
        # to the floader memory type and device address after QUERY
        self.erase_info = erase_info
        self.is_all_ram = True
        # AutoFlashTypeDetect: enabled for download / erase sessions by enable_auto_flash_type_detect();
        # flash_type_switched is set once the flash type is confirmed (first QUERY valid, or
        # the flashloader switched to the other flash type), so that its boot select is programmed
        self.auto_flash_type_detect_enabled = False
        self.flash_type_switched = False
        # set_boot_flash_type() also programmed the SPIC address mode, which needs a reset
        self.addr_mode_programmed = False
        # Logical OTP byte of the SPIC address mode as read (and verified) by set_boot_flash_type(),
        # reused by get_spic_address_mode() instead of reading it again; None if not read
        self.spic_addr_mode_otp_cfg = None
        # All-FF partitions of a split merged image, erased but not programmed
        self._empty_partitions = []
        # build_rsip_meta() results of one download_images() run, see _rsip_meta()
        self._rsip_meta_cache = {}

        self.rom_handler = RomHandler(self)
        self.floader_handler = FloaderHandler(self)

    def __del__(self):
        if self.serial_port:
            if self.is_open() and self.serial_port is not self.external_serial_port:
                try:
                    self.logger.info(f"close {self.serial_port.port}...")
                    if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                        self.serial_port.close(close_tcp=self.close_tcp_on_cleanup)
                    else:
                        self.serial_port.close()
                    self.logger.info(f"{self.serial_port.port} close done")
                except Exception as e:
                    self.logger.error(f"close error: {e}", exc_info=True)
            self.serial_port = None

    @staticmethod
    def _addr_in_rsip_region(partition_offset, regions):
        """Return True if this page offset is covered by an RSIP encrypted region."""
        for r in regions or []:
            start = r['phys_offset']
            end = start + r['phys_size']
            if start <= partition_offset < end:
                return True
        return False

    def is_cancelled(self):
        return self.cancel_event is not None and self.cancel_event.is_set()

    def cancel_io(self):
        if self.serial_port is None:
            return

        for method_name in ("cancel_read", "cancel_write"):
            method = getattr(self.serial_port, method_name, None)
            if callable(method):
                try:
                    method()
                except Exception as err:
                    self.logger.debug(f"{method_name} failed during cancellation: {err}")

        if self.serial_port is self.external_serial_port:
            return

        try:
            if self.is_open():
                if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                    self.serial_port.close(close_tcp=self.close_tcp_on_cleanup)
                else:
                    self.serial_port.close()
        except Exception as err:
            self.logger.debug(f"Close serial port during cancellation failed: {err}")

    def clean_up(self):
        if self.serial_port is not None and self.serial_port is self.external_serial_port:
            # Owned by the caller: leave it open (and its DTR/RTS untouched).
            self.serial_port = None
            return
        if self.serial_port:
            try:
                if self.serial_port.is_open:
                    self.logger.info(f"close {self.serial_port.port}...")
                    if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                        self.serial_port.close(close_tcp=self.close_tcp_on_cleanup)
                    else:
                        self.serial_port.close()
                deadline = time.monotonic() + 3.0
                while self.serial_port.is_open and time.monotonic() < deadline:
                    time.sleep(0.01)
                if self.serial_port.is_open:
                    self.logger.error(f"{self.serial_port.port} close timeout")
                    return ErrType.SYS_IO
                self.logger.info(f"{self.serial_port.port} closed.")
            except Exception as err:
                self.logger.error(f"close error: {err}", exc_info=True)

            self.serial_port = None

    def initial_serial_port(self):
        if self.external_serial_port is not None:
            # Reuse the caller's open port; changing baudrate/timeout on an open
            # pyserial port keeps its DTR/RTS state.
            self.serial_port = self.external_serial_port
            self.serial_port.baudrate = self.profile_info.handshake_baudrate
            self.serial_port.timeout = self.setting.serial_initial_read_timeout_in_second
            self.serial_port.reset_input_buffer()
            return

        # initial serial port
        try:
            # determine whether to use a remote serial port
            self.logger.debug(f"Remote server: self.logger type={type(self.logger)}, value={self.logger}")
            if self.remote_server and self.remote_port:
                self.logger.info(f"Connect to remote serial server: {self.remote_server}:{self.remote_port} (Serial port: {self.serial_port_name})")
                # initialize remote serial port
                if RemoteSerial is None:
                    self.logger.error(f"RemoteSerial doesn't exists at: {remote_service_path} ")
                    sys.exit(1)
                self.serial_port = RemoteSerial(
                    remote_server=self.remote_server,
                    remote_port=self.remote_port,
                    port=self.serial_port_name,
                    baudrate=self.profile_info.handshake_baudrate,
                    logger=self.logger,
                    source="flash"
                )
                if self.remote_password:
                    self.logger.debug("Remote server: password set, will send validate command")
                    self.serial_port.validate(self.remote_password)
                self.serial_port.query_version()
                self.serial_port.open()
                self.logger.info(f"Remote write queue: {'on' if self.serial_port.supports_write_queue else 'off (server without write_queue)'}")
                # The port is on the server: tell USB from UART by the VID the server reports
                if self.serial_port.vid_known:
                    self.port_type_known = True
                    self.is_usb = (self.serial_port.vid == int(_RTK_USB_VID, 16))
                    self.logger.debug(f"Remote port VID: {self.serial_port.vid}, {'USB' if self.is_usb else 'UART'}")
                else:
                    # Old server: keep the former UART flow with the profile based boot delays
                    self.logger.debug("Remote serial server does not report the port VID")
            else:
                # initialize local serial port
                if self.is_usb and self.usb_port_info is not None:
                    self.serial_port = UsbCdcSerial(self.serial_port_name,
                                                    vid=self.usb_port_info.vid,
                                                    serial_number=self.usb_port_info.serial_number,
                                                    location=self.usb_port_info.location,
                                                    baudrate=self.profile_info.handshake_baudrate,
                                                    timeout=self.setting.serial_initial_read_timeout_in_second)
                elif self.is_usb:
                    self.serial_port = serial.Serial(self.serial_port_name,
                                                     baudrate=self.profile_info.handshake_baudrate,
                                                     parity=serial.PARITY_NONE,
                                                     stopbits=serial.STOPBITS_ONE,
                                                     timeout=self.setting.serial_initial_read_timeout_in_second,
                                                     bytesize=serial.EIGHTBITS)
                else:
                    self.serial_port = serial.Serial()
                    self.serial_port.port = self.serial_port_name
                    self.serial_port.baudrate = self.profile_info.handshake_baudrate
                    self.serial_port.parity = serial.PARITY_NONE
                    self.serial_port.stopbits = serial.STOPBITS_ONE
                    self.serial_port.bytesize = serial.EIGHTBITS
                    self.serial_port.timeout = self.setting.serial_initial_read_timeout_in_second
                    # Linux asserts DTR and RTS on tty open; lowering them one by one after the open goes
                    # through DTR=0/RTS=1, the reset state of the DTR/RTS auto reset circuit (Reburn.cfg), which
                    # resets the chip out of download mode. Keep the kernel levels on POSIX, Windows unchanged.
                    on_posix = os.name == "posix"
                    self.serial_port.dtr = on_posix
                    self.serial_port.rts = on_posix
                    self.serial_port.open()
        except Exception as err:
            # pyserial may have opened the OS handle before a later property/open
            # operation failed. Close any partially initialized port immediately;
            # __init__ did not finish, so callers cannot reliably clean it up.
            if self.serial_port is not None:
                try:
                    if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                        self.serial_port.close(close_tcp=self.close_tcp_on_cleanup)
                    else:
                        self.serial_port.close()
                except Exception as close_err:
                    self.logger.error(
                        f"Close serial port after initialization failure failed: {close_err}"
                    )
                finally:
                    self.serial_port = None
            self.logger.error(f"Initialize serial port failed: {err}")
            sys.exit(1)

    # --- check if serial port is open (remote/local compatible) ---
    def is_open(self) -> bool:
        # RemoteSerial, serial.Serial and the macOS UsbCdcSerial all expose is_open
        if self.serial_port is None:
            return False
        return bool(getattr(self.serial_port, "is_open", False))

    def switch_baudrate(self, baud, delay_s, force=False):
        ret = ErrType.OK

        if (baud == self.serial_port.baudrate) and (not force):
            self.logger.debug(f"Don't need to switch baudrate: {baud}")
            return ret

        self.logger.debug(f"Switch baudrate: {self.serial_port.baudrate} -> {baud}")

        try:
            # remote serial port: use set_baudrate to preserve DTR/RTS states
            if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                if self.is_usb:
                    # The USB device re-enumerates once the ROM boots the floader, which kills the
                    # port on the server: reopen it there, as done for a local USB port below
                    ret = self.reopen_remote_port(baud, delay_s)
                else:
                    self.serial_port.set_baudrate(baud)
                    time.sleep(delay_s)
            else:
                # local serial port
                if self.is_usb:
                    for retry in range(10):
                        try:
                            if self.serial_port.is_open:
                                self.serial_port.close()
                            deadline = time.monotonic() + 3.0
                            while self.serial_port.is_open and time.monotonic() < deadline:
                                time.sleep(0.01)
                            if self.serial_port.is_open:
                                self.logger.error(f"{self.serial_port.port} close timeout")
                                return ErrType.SYS_IO
                            ret = ErrType.OK
                            break
                        except Exception as err:
                            ret = ErrType.SYS_IO
                            self.logger.error(f"Exception occurs when try to close port: {str(err)}")
                        time.sleep(0.1)
                    if ret != ErrType.OK:
                        self.logger.warning(f"Close serial port failed")

                if self.serial_port.baudrate != baud:
                    self.serial_port.baudrate = baud

                if self.is_usb:
                    # Reopen as soon as the device re-enumerates instead of the fixed delay_s
                    ret = self.poll_reopen_usb_port(delay_s)
                else:
                    time.sleep(delay_s)
        except Exception as err:
            self.logger.error(f"An exception occurs when switching baudrate: {str(err)}")
            ret = ErrType.SYS_IO

        if ret == ErrType.OK:
            self.logger.debug(f"Switch baudrate success: {baud}")
        else:
            self.logger.debug(f"Switch baudrate failed")

        return ret

    def reopen_remote_port(self, baud, delay_s):
        try:
            self.serial_port.close()
        except Exception as err:
            self.logger.debug(f"Close remote port fail: {err}")
        self.serial_port.baudrate = baud
        return self.poll_reopen_usb_port(delay_s)

    def poll_reopen_usb_port(self, delay_s):
        """Reopen the closed USB port as soon as the device re-enumerates, instead of a fixed
        delay_s: first wait the minimum delay, so that the old port is gone (the ROM drops USB
        10ms after EOT), then poll the open until delay_s plus the former retry time is over."""
        start = time.monotonic()
        time.sleep(min(delay_s, RtSettings.MIN_USB_FLOADER_BOOT_DELAY_IN_MILLISECOND / 1000))
        deadline = start + delay_s + USB_REOPEN_EXTRA_TIMEOUT_IN_SECONDS

        retry = 0
        while True:
            try:
                self.serial_port.open()
                self.logger.debug(f"USB port reopened after {int((time.monotonic() - start) * 1000)}ms")
                return ErrType.OK
            except Exception as err:
                self.logger.debug(f"Reopen USB port retry {retry}#: {err}")
            retry += 1
            if time.monotonic() >= deadline:
                break
            time.sleep(USB_REOPEN_INTERVAL_IN_SECONDS)

        self.logger.error(f"Fail to reopen USB port {self.serial_port_name}")
        return ErrType.SYS_IO

    def read_bytes(self, timeout_seconds, size=1):
        ret = ErrType.OK
        read_ch = None

        try:
            start_time = time.monotonic()
            data_buffer = bytearray()

            while len(data_buffer) < size:
                if self.is_cancelled():
                    return ErrType.SYS_CANCEL, bytes(data_buffer) if data_buffer else None
                if (time.monotonic() - start_time) > timeout_seconds:
                    return ErrType.DEV_TIMEOUT, bytes(data_buffer) if data_buffer else None

                needed = size - len(data_buffer)
                if self.remote_server and hasattr(self.serial_port, "read_wait"):
                    # Woken as soon as the response comes, a sleep polling costs ~1.6ms per frame on Windows
                    remaining = max(0.0, timeout_seconds - (time.monotonic() - start_time))
                    chunk = self.serial_port.read_wait(needed, min(remaining, REMOTE_READ_WAIT_SLICE_IN_SECONDS))
                else:
                    chunk = self.serial_port.read(needed)

                if chunk:
                    data_buffer.extend(chunk)
                elif self.remote_server and not hasattr(self.serial_port, "read_wait"):
                    # RemoteSerial.read() does not block: avoid busy waiting, but only on an
                    # empty buffer, so bytes already received are not delayed by 1ms each
                    time.sleep(0.001)

            ret, read_ch = ErrType.OK, bytes(data_buffer)
        except Exception as err:
            self.logger.error(f"read bytes err: {err}")
            ret = ErrType.SYS_IO

        return ret, read_ch

    def write_bytes(self, data_bytes):
        if self.is_cancelled():
            raise InterruptedError("Flash operation cancelled")
        self.serial_port.write(data_bytes)

    def write_string(self, string):
        if self.is_cancelled():
            raise InterruptedError("Flash operation cancelled")
        bytes_array = string.encode("utf-8")
        self.serial_port.write(bytes_array)

    @staticmethod
    def _normalize_port_name(name):
        """Port name as listed by comports(): macOS lists only the callout node /dev/cu.X,
        so /dev/tty.X (and symlinks to either) name the same port."""
        name = os.path.realpath(name) if name.startswith('/') else name
        if sys.platform == 'darwin' and name.startswith('/dev/tty.'):
            name = '/dev/cu.' + name[len('/dev/tty.'):]
        return name

    def is_realtek_usb(self):
        if self.remote_server:
            return False
        target = self._normalize_port_name(self.serial_port_name)
        for info in serial.tools.list_ports.comports():
            if self._normalize_port_name(info.device) == target:
                # hwid: USB VID:PID=0BDA:8722 SER=5 LOCATION=1-1
                return (info.vid == int(_RTK_USB_VID, 16)) or (_RTK_USB_VID in (info.hwid or ''))
        self.logger.debug(f"{self.serial_port_name} not found by comports(), handled as UART")
        return False

    def libusb_port_info(self):
        # macOS only: its CDC-ACM driver splits each write into <=384-byte USB transfers, which the
        # ROM USB download handler rejects, so talk to the port through libusb instead
        if sys.platform != "darwin" or UsbCdcSerial is None:
            return None
        target = self._normalize_port_name(self.serial_port_name)
        for info in serial.tools.list_ports.comports():
            if self._normalize_port_name(info.device) == target:
                return info
        return None

    def reset_into_rom_download_mode(self, send_esc, boot_delay=None):
        """ESC (gets the ROM out of its boot wait, e.g. empty flash) and reboot uartburn at the log
        baudrate, then handshake on the first ROM NAK at the handshake baudrate. UART only."""
        if boot_delay is None:
            boot_delay = self.setting.rom_boot_delay_in_second
        self.switch_baudrate(self.profile_info.log_baudrate, self.setting.baudrate_switch_delay_in_second)
        self.logger.debug("Try to reset device...")
        self.serial_port.flushOutput()
        if send_esc:
            self.write_bytes(CmdEsc)
            # Kept: an APP shell that gets the reboot command right after ESC takes both as one
            # escape sequence and does not reboot
            time.sleep(0.02)
        if self.profile_info.is_amebad():
            self.serial_port.flushOutput()
            self.write_bytes(CmdSetBackupRegister)
            time.sleep(0.02)
        self.serial_port.flushOutput()
        self.write_bytes(CmdResetIntoDownloadMode)
        # Wait only until the command is sent, instead of a fixed 20ms: the ROM sends its first NAK
        # ~8ms after the reboot command, before the 20ms were over. A remote write returns once the
        # server wrote it to the port.
        self.wait_tx_done()

        # Poll for the ROM NAK instead of a fixed boot delay, within the former worst case
        # (boot delay, 50ms and the check alive timeout), and BAUDSET on the first one.
        timeout_s = boot_delay + 0.05 + self.setting.rom_check_alive_timeout_in_second
        if self.profile_info.log_baudrate == self.profile_info.handshake_baudrate:
            # Same baudrate: no switch, look for the NAK in the reboot echo and boot log as they come.
            # They are ASCII text, without the NAK byte 0x15
            self.logger.debug(
                f'Check whether reset in ROM download mode with baudrate {self.profile_info.handshake_baudrate}')
            return self.handshake_on_rom_nak(timeout_s)

        # The boot log comes at the log baudrate, the NAK at the handshake baudrate: switch at once
        # and drop what was read before, mostly garbage at the handshake baudrate. The first NAK may
        # already be its last byte (the ROM boots while the baudrate is switched): BAUDSET on it at
        # once, a garbage byte that only looks like a NAK just costs the short BAUDSET timeout.
        self.switch_baudrate(self.profile_info.handshake_baudrate, 0)
        dropped = self.drain_input()
        self.logger.debug(
            f'Check whether reset in ROM download mode with baudrate {self.profile_info.handshake_baudrate}')
        return self.handshake_on_rom_nak(timeout_s, nak_pending=dropped.endswith(bytes([NAK])))

    def wait_tx_done(self):
        """Block until the bytes written are sent out of the local port. Remote ports have nothing
        to wait for: RemoteSerial.write() returns after the server wrote them."""
        if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
            return
        try:
            self.serial_port.flush()
        except Exception as err:
            # e.g. a port without flush(): fall back to the former wait
            self.logger.debug(f"Wait tx done fail: {err}")
            time.sleep(0.02)

    def sense_floader(self):
        """SENSE at the download baudrate: OK if the device is already in the floader"""
        if not self.is_usb:
            self.switch_baudrate(self.baudrate, self.setting.baudrate_switch_delay_in_second, True)
        self.logger.debug(f"Check whether in floader with baudrate {self.baudrate}")
        ret, _ = self.floader_handler.sense(self.setting.sync_response_timeout_in_second)
        if ret == ErrType.OK:
            self.logger.debug("Floader handshake ok")
        else:
            self.logger.debug(f"Floader handshake fail: {ret}")
        return ret

    # Default probing order of the device states when the Handshake one fails: a ROM already in
    # download mode only needs its NAK, an empty flash ESC + reboot uartburn, an APP the '#' probe
    # and reboot uartburn without ESC, and the floader SENSE comes last
    HANDSHAKE_PROBE_ORDER = ("download", "rom", "app", "floader")

    def handshake_state(self, state, boot_delay=None):
        """Handshake with the device in one state only. Returns (ret, is_floader).
        download: ROM download mode, check alive (NAK) and BAUDSET;
        rom: empty flash, ESC (the ROM waits in its boot until it) + reboot uartburn;
        app: '#' of the APP shell, then reboot uartburn without ESC (the shell would take
             the reboot command right after ESC as part of an escape sequence);
        floader: SENSE."""
        ret, is_floader = ErrType.SYS_IO, False
        try:
            if state == "floader":
                ret = self.sense_floader()
                is_floader = (ret == ErrType.OK)
            elif state == "download":
                if not self.is_usb:
                    self.switch_baudrate(self.profile_info.handshake_baudrate, self.setting.baudrate_switch_delay_in_second)
                ret = self.rom_handler.handshake()
            elif state == "app":
                # Not with an unknown port type (old remote server): it may be USB, without shell
                if self.port_type_known and self.probe_app_mode():
                    ret = self.reset_into_rom_download_mode(send_esc=False, boot_delay=boot_delay)
                elif self.probe_got_rom_nak:
                    # The Enter got a ROM NAK: in download mode after all (e.g. pressed in between)
                    ret = self.rom_handler.handshake(check_alive=False)
            else:
                ret = self.reset_into_rom_download_mode(send_esc=True, boot_delay=boot_delay)
        except Exception as err:
            self.logger.debug(f"Handshake {state} exception: {err}")
            ret, is_floader = ErrType.SYS_IO, False
        return ret, is_floader

    def probe_states(self, first=None):
        """The states to try in turn: first (default Handshake, --handshake), then the others in
        HANDSHAKE_PROBE_ORDER. USB: only the ROM download mode and the floader enumerate the
        port, and the port has no APP shell, so app and rom are taken as download. An old remote
        server without the port VID (USB or UART unknown): the default order only, as before."""
        if self.is_usb:
            return ["download", "floader"] if self.setting.handshake != "floader" else ["floader", "download"]
        if first is None:
            if not self.port_type_known:
                return list(self.HANDSHAKE_PROBE_ORDER)
            first = self.setting.handshake
        return [first] + [s for s in self.HANDSHAKE_PROBE_ORDER if s != first]

    def check_download_mode(self, first=None):
        """Handshake with the device in the first state (default Handshake, --handshake), without
        the timeouts of the other states; if it fails, probe the other states in
        HANDSHAKE_PROBE_ORDER: ROM download mode (NAK), empty flash (ESC + reboot uartburn),
        APP, floader. Returns (ret, is_floader)."""
        boot_delay = self.setting.usb_rom_boot_delay_in_second if self.use_usb_boot_delay() else self.setting.rom_boot_delay_in_second
        states = self.probe_states(first)
        self.logger.debug(f"Handshake first: {states[0]}, then {', '.join(states[1:])}")
        ret, is_floader = ErrType.SYS_IO, False
        for i, state in enumerate(states):
            ret, is_floader = self.handshake_state(state, boot_delay)
            if ret == ErrType.OK:
                self.logger.debug(f"Handshake {state} ok{', device in floader' if is_floader else ''}")
                return ret, is_floader
            self.logger.debug(f"Handshake {state} fail: {ret}"
                              + (f", try {states[i + 1]}" if i + 1 < len(states) else ""))
            # Drop the late replies; each state sets its own baudrate
            self.serial_port.flushInput()
        return ret, is_floader

    def drain_input(self):
        """flushInput(), but return the bytes dropped from the receive buffer"""
        port = self.serial_port
        data = b""
        try:
            n = port.in_waiting if hasattr(port, "in_waiting") else port.inWaiting()
            if n > 0:
                data = port.read(n)
        except Exception as err:
            self.logger.debug(f"Drain input fail: {err}")
        port.flushInput()
        self.logger.debug(f"Drop {len(data)}B received{', last one NAK' if data.endswith(bytes([NAK])) else ''}")
        return data

    def handshake_on_rom_nak(self, timeout_s, nak_pending=False):
        """Send BAUDSET at once on each ROM NAK, without waiting for a second one: the ROM ACK
        tells it is in download mode. nak_pending: the caller already dropped a byte that looks like
        a NAK. A boot log byte that only looks like a NAK (read at another baudrate) costs a short
        BAUDSET timeout, then the next NAK is waited for. Falls back to the former handshake (check
        alive first) when no NAK comes within timeout_s."""
        start = time.monotonic()
        got_nak = False
        ret = ErrType.DEV_TIMEOUT
        while time.monotonic() - start < timeout_s:
            if nak_pending:
                nak_pending = False
                self.logger.debug("ROM NAK already received before the baudrate switch")
            else:
                r, ch = self.read_bytes(0.01, 1)
                if r == ErrType.DEV_TIMEOUT:
                    continue
                if r != ErrType.OK:
                    return r
                if ch[0] != NAK:
                    continue
                self.logger.debug(f"ROM NAK received after {int((time.monotonic() - start) * 1000)}ms")

            got_nak = True
            ret = self.rom_handler.handshake(check_alive=False, baudset_timeout=ROM_NAK_BAUDSET_TIMEOUT_IN_SECONDS, retry_count=1)
            # Only a BAUDSET without ACK is retried on the next NAK: after the ACK the ROM switched
            # its baudrate, a later failure is handled by the caller as before
            if (ret == ErrType.OK) or self.rom_handler.baudset_acked:
                return ret
            self.serial_port.flushInput()

        if got_nak:
            self.logger.debug(f"ROM handshake fail on every NAK in {int(timeout_s * 1000)}ms: {ret}")
            return ret

        self.logger.debug(f"ROM NAK not received in {int(timeout_s * 1000)}ms")
        return self.rom_handler.handshake()

    def use_usb_boot_delay(self):
        """USB boot delays for a USB port. A remote port of an old server that does not report
        the VID may be USB as well: then as before, by the USB download support of the IC."""
        return self.is_usb if self.port_type_known else self.profile_info.support_usb_download

    def probe_app_mode(self):
        """Send Enter at the log baudrate: True if the APP shell answers with the '#' prompt.
        Returns early on a ROM NAK (self.probe_got_rom_nak), and leaves the port at the log baudrate."""
        self.probe_got_rom_nak = False
        self.switch_baudrate(self.profile_info.log_baudrate, self.setting.baudrate_switch_delay_in_second)
        self.serial_port.flushInput()
        self.write_bytes(CmdEnter)

        deadline = time.monotonic() + APP_PROBE_TIMEOUT_IN_SECONDS
        while time.monotonic() < deadline:
            ret, ch = self.read_bytes(0.01, 1)
            if ret == ErrType.DEV_TIMEOUT:
                continue
            if ret != ErrType.OK:
                break
            if ch[0] == APP_SHELL_PROMPT:
                self.logger.debug("APP probe: '#' received, device in application mode")
                return True
            if ch[0] == NAK:
                # The ROM handshake drops the unexpected Enter and sends NAK at once
                # (xmodem_handshake()): it is alive, no need to wait for the next NAK
                self.probe_got_rom_nak = True
                self.logger.debug("APP probe: NAK received, device in ROM download mode")
                break

        return False

    def show_device_info(self):
        ret = ErrType.OK

        self.logger.info("Device info:")
        self.logger.info(f'* DID: {hex(self.device_info.did)}')
        self.logger.info(f'* ImageType: 0x{format(self.device_info.image_type, "04x")}')
        self.logger.info(
            f'* CmdSetVersion: {(self.device_info.cmd_set_version >> 8) & 0xFF}.{self.device_info.cmd_set_version & 0xFF}')
        if self.device_info.is_boot_from_nand():
            self.logger.info(f'* MemoryType: NAND')
            self.logger.info(f'* FlashMID: 0x{format(self.device_info.flash_mid, "02X")}')  # customized, do not modify
            if self.device_info.flash_mid == FlashUtils.NandMfgMicron.value:
                self.logger.info(f'* FlashDID: 0x{format(self.device_info.flash_did & 0xFF, "02x")}{format((self.device_info.flash_did >> 8) & 0xFF, "02x")}')
            else:
                self.logger.info(f'* FlashDID: 0x{format(self.device_info.flash_did, "02X")}')
            self.logger.info(f'* FlashMFG: {self.device_info.flash_mfg}')
            self.logger.info(f'* FlashModel: {self.device_info.flash_model}')
            self.logger.info(
                f'* FlashCapacity: {self.device_info.flash_capacity // 1024 // 1024 // (1024 // 8)}Gb/{self.device_info.flash_capacity // 1024 // 1024}MB')
            self.logger.info(f'* FlashBlockSize: {self.device_info.flash_block_size() // 1024}KB')
            self.logger.info(f'* FlashPageSize: {self.device_info.flash_page_size}B')
            self.logger.info(f'* FlashOobSize: {self.device_info.flash_oob_size}B')
            self.logger.info(f'* FlashPagesPerBlock: {self.device_info.flash_pages_per_block}')
            self.logger.info(f'* FlashBlocksPerLun: {self.device_info.flash_blocks_per_lun}')
            self.logger.info(f'* FlashLunsPerTarget: {self.device_info.flash_luns_per_target}')
            self.logger.info(f'* FlashTargets: {self.device_info.flash_targets}')
            self.logger.info(f'* FlashMaxBadBlocksPerLun: {self.device_info.flash_max_bad_block_per_lun}')
            self.logger.info(f'* FlashReqHostEccLevel: {self.device_info.flash_req_host_ecc_level}')
        else:
            self.logger.info(f'* MemoryType: NOR')
            self.logger.info(f'* FlashMID: {format(self.device_info.flash_mid, "02X")}')
            self.logger.info(f'* FlashDID: 0x{format(self.device_info.flash_did & 0xFF, "02x")}{format((self.device_info.flash_did >> 8) & 0xFF, "02x")}')
            self.logger.info(
                f'* FlashCapacity: {self.device_info.flash_capacity // 1024 // (1024 // 8)}Mb/{self.device_info.flash_capacity // 1024 // 1024}MB')
            self.logger.info(f'* FlashPageSize: {self.device_info.flash_page_size}B')

        self.logger.info(f'* WiFiMAC: {self.device_info.get_wifi_mac_text()}')
        self.logger.info(f'* UUID: 0x{self.device_info.uuid:08X}')

        if (self.device_info.did != self.profile_info.device_id) and (self.device_info.did != 0xFFFF):
            self.logger.error("Device ID mismatch:")
            self.logger.error(f'* Device: {hex(self.device_info.did)}')
            self.logger.error(f'* Device Profile: {hex(self.profile_info.device_id)}')
            return ErrType.SYS_PARAMETER

        # The device profile does not tell NOR from NAND: the flash type reported by the
        # device is used for the download, no flash type match with the profile

        if self.device_info.is_boot_from_nand():
            if self.device_info.flash_req_host_ecc_level > 0:
                # The tool relies on the internal ECC of the NAND; download anyway but warn
                self.logger.warning(f"NAND flash requires {self.device_info.flash_req_host_ecc_level}-bit host ECC, "
                                    f"which is not supported, continue without host ECC")
            if self.device_info.flash_pages_per_block != FlashUtils.NandDefaultPagePerBlock.value:
                self.logger.error(
                    f"Unsupported NAND flash model with {self.device_info.flash_pages_per_block} pages per block")
                return ErrType.SYS_IO

        program_param1 = self.setting.program_config1.to_bytes(8, byteorder="little")
        program_param2 = self.setting.program_config2.to_bytes(8, byteorder="little")
        param = [program_param1, program_param2]
        ret = self.floader_handler.config(param)
        if ret != ErrType.OK:
            self.logger.error(f"Config device fail: {ret}")

        return ret

    def _enter_download_mode_once(self):
        """One round of entering download mode: ROM handshake -> ESC + reboot uartburn ->
        floader SENSE (check_download_mode()), with the DTR/RTS timing on UART if enabled,
        either first or after check_download_mode() fails. Returns (ret, is_floader, error).

        After the DTR/RTS timing the device should be in the ROM download mode: handshake it as
        download first, since the ESC sent by rom cancels the ROM download mode and boots the
        device normally when the handshake baudrate is the log baudrate (e.g. RTL8720F)."""
        is_floader = False
        dtr_rts = (not self.is_usb) and (self.setting.auto_switch_to_download_mode_with_dtr_rts != 0)
        first = None

        # default disable auto_switch_to_download_mode_with_dtr_rts_first
        # if need to enter download mode with dtr/rts first, enable auto_switch_to_download_mode_with_dtr_rts_first
        if dtr_rts and (self.setting.auto_switch_to_download_mode_with_dtr_rts_first != 0):
            ret = self.auto_enter_download_mode()
            if ret != ErrType.OK:
                return ret, is_floader, f"Enter download mode by DTR/RTS fail: {ret}"
            first = "download"

        ret, is_floader = self.check_download_mode(first)
        if ret == ErrType.OK:
            return ret, is_floader, None

        # default enable dtr/rts
        # if reboot uartburn not work, will try enter download mode with dtr/rts
        if not dtr_rts:
            return ret, is_floader, f"Enter download mode fail: {ret}"

        ret = self.auto_enter_download_mode()
        if ret != ErrType.OK:
            return ret, is_floader, f"Enter download mode by DTR/RTS fail: {ret}"

        ret, is_floader = self.check_download_mode("download")
        if ret != ErrType.OK:
            return ret, is_floader, f"Enter download mode fail: {ret}"
        return ret, is_floader, None

    def enter_download_mode(self):
        """Enter download mode. When the first round fails, rounds are retried for
        EnterDownloadModeRetryTimeoutInMillisecond, e.g. for a JIG pressed down after the
        download is started; 0 does not retry. A round started before the timeout is run
        to its end. Returns (ret, is_floader)."""
        timeout = self.setting.enter_download_mode_retry_timeout_in_second
        ret, is_floader, error = self._enter_download_mode_once()
        if ret == ErrType.OK or timeout <= 0:
            if ret != ErrType.OK:
                self.logger.error(error)
            return ret, is_floader

        self.logger.info(f"Enter download mode fail, retry for {int(timeout * 1000)}ms")
        self.logger.debug(f"Enter download mode round 1 fail: {error}")
        deadline = time.monotonic() + timeout
        retry = 0
        while True:
            if self.is_cancelled():
                return ErrType.SYS_CANCEL, False
            left = deadline - time.monotonic()
            if left <= 0:
                break
            retry += 1
            # The first retry starts right after the timeout is logged, its time left tells nothing
            if retry == 1:
                self.logger.info(f"Enter download mode retry {retry}")
            else:
                self.logger.info(f"Enter download mode retry {retry}, {int(left * 1000)}ms left")
            ret, is_floader, error = self._enter_download_mode_once()
            if ret == ErrType.OK:
                return ret, is_floader
            self.logger.debug(f"Enter download mode retry {retry} fail: {error}")
            # A round may fail at once, e.g. on a port that is not ready: no busy loop
            time.sleep(0.1)
        self.logger.error(f"Enter download mode fail after retrying for {int(timeout * 1000)}ms ({retry} retries): {error}")
        return ret, is_floader

    def prepare(self, show_device_info=True):
        ret = ErrType.OK
        floader_init_baud = self.baudrate if self.is_usb else (self.profile_info.handshake_baudrate if
                                                               (self.setting.switch_baudrate_at_floader == 1) else self.baudrate)
        boot_delay = self.setting.usb_floader_boot_delay_in_second if self.use_usb_boot_delay() else self.setting.floader_boot_delay_in_second

        ret, is_floader = self.enter_download_mode()
        if ret != ErrType.OK:
            return ret

        if not is_floader:
            # download flashloader to RAM
            ret = self.rom_handler.download_floader()
            if ret != ErrType.OK:
                self.rom_handler.abort()
                self.logger.error(f"Flashloader download fail: {ret}")
                return ret

            # UART: poll SENSE until the floader is up instead of the fixed boot delay. Not with
            # SwitchBaudrateAtFloader (BAUDSET comes first) nor USB (the port re-enumerates).
            poll_boot = (not self.is_usb) and (self.setting.switch_baudrate_at_floader == 0)
            ret = self.switch_baudrate(floader_init_baud, 0 if poll_boot else boot_delay, True)
            if ret != ErrType.OK:
                self.logger.error(f"Flashloader boot fail: {ret}")
                return ret

            # A whole SENSE response OK got by the poll is the floader handshake itself
            handshaked = False
            if poll_boot:
                _, handshaked = self.floader_handler.wait_boot(boot_delay)

            if handshaked:
                self.logger.debug("Floader handshake done by the boot poll")
            else:
                ret = self.floader_handler.handshake(self.baudrate)
                if ret != ErrType.OK:
                    self.logger.error(f"Flashloader handshake fail: {ret}")
                    return ret

        ret, self.device_info = self.floader_handler.query()
        if ret != ErrType.OK:
            self.logger.error(f"Query fail: {ret}")
            return ret

        ret = self.auto_detect_flash_type()
        if ret != ErrType.OK:
            return ret

        # The flash type is known from here on
        ret = self.check_protocol()
        if ret != ErrType.OK:
            return ret

        # Boot select OTP only: the flashloader already runs on the detected flash type,
        # so no reset is needed (a 4-byte address mode change resets the device later)
        ret = self.set_boot_flash_type()
        if ret != ErrType.OK:
            return ret

        ret = self.resolve_erase_info()
        if ret != ErrType.OK:
            return ret

        if not show_device_info:
            return ret

        ret = self.show_device_info()

        return ret

    def flash_lock_register(self):
        """Return (read cmd, write cmd, address, BP mask) of the flash block protection register"""
        if self.device_info.is_boot_from_nand():
            bp_mask = FlashUtils.NandRegProtectionBpMask.value
            if self.device_info.flash_mid in (FlashUtils.NandMfgWinbond.value, FlashUtils.NandMfgMicron.value):
                bp_mask = FlashUtils.NandRegProtectionBpMaskWinbondMicron.value
            return (FlashUtils.NandCmdGetFeatures.value, FlashUtils.NandCmdSetFeatures.value,
                    FlashUtils.NandRegProtection.value, bp_mask)

        return (FlashUtils.NorCmdReadStatusReg1.value, FlashUtils.NorCmdWriteStatusReg1.value,
                0, FlashUtils.NorStatusReg1BpMask.value)

    def check_flash_lock(self, flash_status):
        ret = ErrType.OK

        cmd, _, address, bp_mask = self.flash_lock_register()

        ret, protection = self.read_flash_status_register(cmd, address)
        flash_status.protection = protection
        if ret == ErrType.OK:
            if (protection & bp_mask) != 0:
                flash_status.is_locked = True

        return ret

    def check_and_process_flash_lock(self, flash_status):
        """Remove the flash block protection if any, restore_flash_lock() writes it back
        after the erase/program"""
        ret = self.check_flash_lock(flash_status)
        if ret != ErrType.OK:
            self.logger.error(f"Flash protection check fail: {ret}")

        if flash_status.is_locked:
            # Set before unlocking: a partly applied unlock must still be restored
            flash_status.need_unlock = True
            self.logger.debug(f"Remove the flash block protection: {hex(flash_status.protection)}")
            ret = self.unlock_flash()
            if ret != ErrType.OK:
                self.logger.error(f"Fail to remove the flash lock protection: {ret}")
                return ret

        return ret

    def unlock_flash(self):
        return self.lock_flash(0)

    def lock_flash(self, protection):
        rd_cmd, wr_cmd, address, bp_mask = self.flash_lock_register()

        ret = self.write_flash_status_register(wr_cmd, address, protection)
        if ret != ErrType.OK:
            return ret

        # The flash ignores the write silently while its status register is protected
        # (e.g. SRP with WP# low), and the flashloader reports success anyway: read back
        ret, status = self.read_flash_status_register(rd_cmd, address)
        if ret != ErrType.OK:
            return ret
        if (status & bp_mask) != (protection & bp_mask):
            self.logger.error(f"Flash block protection verify fail: write {hex(protection)}, read back {hex(status)}")
            return ErrType.SYS_CHECKSUM

        return ret

    def restore_flash_lock(self, flash_status):
        """Restore the block protection removed by check_and_process_flash_lock(), whether
        the operation in between passed or not. Only once, as it may be called again
        on the way out."""
        if not flash_status.need_unlock:
            return ErrType.OK
        flash_status.need_unlock = False

        self.logger.debug(f"Restore the flash block protection: {hex(flash_status.protection)}")
        ret = self.lock_flash(flash_status.protection)
        if ret != ErrType.OK:
            self.logger.error(f"Fail to restore the flash block protection: {ret}")
        return ret

    def read_flash_status_register(self, cmd, address):
        return self.floader_handler.read_status_register(cmd, address)

    def write_flash_status_register(self, cmd, address, status):
        return self.floader_handler.write_status_register(cmd, address, status)

    # Status registers of --read-flash-status / --write-flash-status: name -> (read cmd, write cmd, address)
    FLASH_SR_REGS_NOR = {
        "SR1": (FlashUtils.NorCmdReadStatusReg1.value, FlashUtils.NorCmdWriteStatusReg1.value, 0),
        "SR2": (FlashUtils.NorCmdReadStatusReg2.value, FlashUtils.NorCmdWriteStatusReg2.value, 0),
        "SR3": (FlashUtils.NorCmdReadStatusReg3.value, FlashUtils.NorCmdWriteStatusReg3.value, 0),
    }
    FLASH_SR_REGS_NAND = {
        "SR1": (FlashUtils.NandCmdGetFeatures.value, FlashUtils.NandCmdSetFeatures.value, FlashUtils.NandRegProtection.value),
        "SR2": (FlashUtils.NandCmdGetFeatures.value, FlashUtils.NandCmdSetFeatures.value, FlashUtils.NandRegFeature.value),
    }

    def flash_sr_regs(self):
        """Status registers by name for the flash type the device reported: NOR SR1~3, NAND protection (SR1)
        and feature (SR2) register"""
        return self.FLASH_SR_REGS_NAND if self.device_info.is_boot_from_nand() else self.FLASH_SR_REGS_NOR

    def describe_flash_reg(self, name, value):
        """Status register value with its protection related bits, for the flash lock logs"""
        is_nand = self.device_info.is_boot_from_nand()
        rd_cmd, _, address = self.flash_sr_regs()[name]
        reg = f"REG 0x{address:02X}" if is_nand else f"0x{rd_cmd:02X}"
        text = f"{name} ({reg}) = 0x{value:02X}"
        bp_mask = self.flash_lock_register()[3]
        if name == "SR1":
            text += f", BP bits 0x{value & bp_mask:02X}: {'locked' if (value & bp_mask) else 'unlocked'}"
            if (not is_nand) and (value & NOR_SR1_SRP0):
                text += ", SRP0=1"
        elif name == "SR2" and not is_nand:
            text += (f", SRP1={1 if value & NOR_SR2_SRP1 else 0} QE={1 if value & NOR_SR2_QE else 0} "
                     f"LB=0x{(value & NOR_SR2_LB_MASK) >> 3:X} CMP={1 if value & NOR_SR2_CMP else 0}")
        return text

    def read_flash_regs(self, names):
        """Read the named status registers: (ret, {name: value})"""
        values = {}
        regs = self.flash_sr_regs()
        for name in names:
            rd_cmd, _, address = regs[name]
            ret, value = self.read_flash_status_register(rd_cmd, address)
            if ret != ErrType.OK:
                self.logger.error(f"Read {name} fail: {ret}")
                return ret, values
            values[name] = value
        return ErrType.OK, values

    def check_flash_reg_write(self, name, old, new):
        """Reasons the NOR status register write of old -> new is risky (empty if none): it may break the
        quad read, or lock the flash for good, so it needs --force-flash-status"""
        if self.device_info.is_boot_from_nand():
            return []
        risks = []
        if name == "SR2":
            if (old ^ new) & NOR_SR2_QE:
                risks.append(f"QE {1 if old & NOR_SR2_QE else 0} -> {1 if new & NOR_SR2_QE else 0} (quad read may fail)")
            if (new & ~old) & NOR_SR2_LB_MASK:
                risks.append(f"sets LB bits 0x{(new & ~old) & NOR_SR2_LB_MASK:02X} (one time program, "
                             f"locks the security registers for good)")
        return risks

    def write_flash_regs(self, writes, force=False):
        """Write status registers in order, writes: list of (name, value, mask), mask None for the whole byte.
        Only the mask bits change: new = (old & ~mask) | (value & mask). Each write is read back and checked."""
        regs = self.flash_sr_regs()
        is_nand = self.device_info.is_boot_from_nand()
        names = list(dict.fromkeys(name for name, _, _ in writes))
        for name in names:
            if name not in regs:
                self.logger.error(f"{name} is not supported on {'NAND' if is_nand else 'NOR'} flash")
                return ErrType.SYS_PARAMETER
        # NOR: SR1 and SR2 are also read when not written, for the SRP0 + SRP1 check below
        read_names = names if is_nand else list(dict.fromkeys(names + ["SR1", "SR2"]))
        ret, values = self.read_flash_regs(read_names)
        if ret != ErrType.OK:
            return ret
        for name in names:
            self.logger.info(f"Before: {self.describe_flash_reg(name, values[name])}")

        # Plan all writes first, so that a risky one is refused before anything is written
        plan = []
        expect = dict(values)
        for name, value, mask in writes:
            old = expect[name]
            new = value if mask is None else ((old & ~mask) | (value & mask)) & 0xFF
            plan.append((name, old, new))
            expect[name] = new
        risks = []
        for name, old, new in plan:
            risks += [f"{name}: {r}" for r in self.check_flash_reg_write(name, old, new)]
        if not is_nand:
            # Checked after every step, not only on the final values: once a step makes SRP0 and SRP1
            # both 1, the status registers are locked and the later writes are ignored. Only a step that
            # newly makes them both 1 is refused, so that an already locked flash can still be read back
            def srp_locked(sr):
                return bool(sr["SR1"] & NOR_SR1_SRP0) and bool(sr["SR2"] & NOR_SR2_SRP1)
            state = {"SR1": values["SR1"], "SR2": values["SR2"]}
            for step, (name, old, new) in enumerate(plan, 1):
                locked = srp_locked(state)
                if name in state:
                    state[name] = new
                if (not locked) and srp_locked(state):
                    risks.append(f"step {step} {name} 0x{old:02X} -> 0x{new:02X}: SRP0=1 and SRP1=1 "
                                 f"(status registers locked for good or until power down)")
                    break
        if risks:
            for r in risks:
                self.logger.error(f"Risky status register write: {r}")
            if not force:
                self.logger.error("Refused, add --force-flash-status to write anyway")
                return ErrType.SYS_PARAMETER
            self.logger.warning("Written anyway: --force-flash-status")
        if not is_nand:
            # A write after SRP0 is set is ignored by the flash while WP# is low
            srp0_at = next((i for i, (name, old, new) in enumerate(plan)
                            if name == "SR1" and (new & NOR_SR1_SRP0) and not (old & NOR_SR1_SRP0)), None)
            if srp0_at is not None and srp0_at < len(plan) - 1:
                self.logger.warning("SR1 SRP0 is set before other writes: they are ignored while WP# is low, "
                                    "write SR1 last")

        for name, old, new in plan:
            rd_cmd, wr_cmd, address = regs[name]
            self.logger.info(f"Write {name}: 0x{old:02X} -> 0x{new:02X}")
            ret = self.write_flash_status_register(wr_cmd, address, new)
            if ret != ErrType.OK:
                self.logger.error(f"Write {name} fail: {ret}")
                return ret
            # The flash ignores the write silently, e.g. SRP with WP# low, a one time bit, or no such
            # register, while the flashloader reports success: read back
            ret, status = self.read_flash_status_register(rd_cmd, address)
            if ret != ErrType.OK:
                self.logger.error(f"Read back {name} fail: {ret}")
                return ret
            if status != new:
                self.logger.error(f"{name} verify fail: write 0x{new:02X}, read back 0x{status:02X}")
                return ErrType.SYS_CHECKSUM

        ret, values = self.read_flash_regs(names)
        if ret == ErrType.OK:
            for name in names:
                self.logger.info(f"After: {self.describe_flash_reg(name, values[name])}")
        return ret

    def dtr_rts_timing_mapping(self, timing_list):
        ret = ErrType.OK

        if not self.serial_port.is_open:
            return ErrType.SYS_IO

        dtr = self.serial_port.dtr
        rts = self.serial_port.rts

        for key_val in timing_list:
            for key, val in key_val.items():
                if key.upper() == "DTR":
                    self.serial_port.dtr = (val != 0)
                elif key.upper() == "RTS":
                    self.serial_port.rts = (val != 0)
                elif key.upper() == "DELAY":
                    time.sleep(val / 1000)
                else:
                    self.logger.error(f"Unsupport DTR/RTS timing type: [{key}: {val}]")

        self.serial_port.dtr = dtr
        self.serial_port.rts = rts

        return ret

    def auto_enter_download_mode(self):
        ret = ErrType.OK

        if not self.serial_port.is_open:
            return ErrType.SYS_IO

        reburn_timing_file = os.path.join(RtkUtils.get_executable_root_path(), self.setting.auto_switch_to_download_mode_with_dtr_rts_file)
        if os.path.exists(reburn_timing_file):
            reburn_timing = ConfigUtils.get_key_value_pairs(self.logger, reburn_timing_file)
            try:
                if reburn_timing:
                    if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                        self.serial_port.control_dtr_rts(reburn_timing, "enter_download_mode")
                    else:
                        ret = self.dtr_rts_timing_mapping(reburn_timing)
            except Exception as err:
                self.logger.error(f"Fail to auto enter download mode: {err}")
                ret = ErrType.SYS_IO
        else:
            self.logger.debug(f"{reburn_timing_file} is not exists!")

        return ret

    def auto_reset_device(self):
        ret = ErrType.OK

        if not self.serial_port.is_open:
            return ErrType.SYS_IO

        reset_timing_file = os.path.join(RtkUtils.get_executable_root_path(), self.setting.auto_reset_device_with_dtr_rts_file)
        if os.path.exists(reset_timing_file):
            reset_timing = ConfigUtils.get_key_value_pairs(self.logger, reset_timing_file)
            try:
                if reset_timing:
                    if RemoteSerial and isinstance(self.serial_port, RemoteSerial):
                        self.serial_port.control_dtr_rts(reset_timing, "reset_device")
                    else:
                        ret = self.dtr_rts_timing_mapping(reset_timing)
            except Exception as err:
                self.logger.error(f"Fail to reset device: {err}")
                ret = ErrType.SYS_IO
        else:
            self.logger.debug(f"{reset_timing_file} is not exists!")

        return ret

    def burn_key(self, key_type, lock, address, key_data=b"", raw_data=b"", enc_data=b""):
        """Program a key into OTP via KEY_PROG + SENSE.

        Device-unique (一机一密): key_data is empty.
            Device generates the key with TRNG; no RawData/EncData needed.

        Model-unique (一型一密): key_data is provided.
            Host auto-generates a random RawData block and computes
            EncData = AES_ECB(KeyData, RawData) when they are not explicitly
            supplied.  This allows the device to verify the written key via the
            same AES operation without re-reading the key plaintext.
        """
        self.logger.info(f"Program key at {hex(address)}, "
                         f"type={key_type}, lock={lock}, "
                         f"mode={'device-unique' if not key_data else 'model-unique'}")

        if key_data:
            if not raw_data:
                raw_data = os.urandom(16)
                self.logger.debug(f"Generated RawData: {raw_data.hex()}")
            if not enc_data:
                try:
                    enc_data = RtkUtils.aes_ecb_encrypt(key_data, raw_data)
                    self.logger.debug(f"Computed EncData: {enc_data.hex()}")
                except Exception as e:
                    self.logger.error(f"Failed to compute EncData: {e}")
                    return ErrType.SYS_PARAMETER

        return self.floader_handler.key_prog(key_type, lock, address, key_data, raw_data, enc_data)

    def burn_security_enable_bit(self, name, phy_bit):
        """Permanently enable a security feature by clearing its physical-OTP bit.

        The device reads a bit value of 0 as enabled, and physical OTP only
        programs 1->0, so enabling is irreversible. The byte is read first and
        only the target bit cleared, matching OTP_ClearPhyBit() used by
        AT+SEC=RSIP_EN,perm: bits already blown for other features stay as they
        are, and OTP_Write8() is not asked for a 1->0 transition it cannot make
        (which it would report as "OTP can't from .. to ..").
        The reversible logical-OTP path is not covered here.
        """
        self.logger.info(f"Permanently enable {name}: clear physical OTP "
                         f"{hex(OtpSecEnAddr)}[{phy_bit}] (irreversible)")

        ret, buf = self.floader_handler.otp_read_physical_map(OtpSecEnAddr, 1)
        if ret != ErrType.OK:
            self.logger.error(f"Fail to read physical OTP {hex(OtpSecEnAddr)}: {ret}")
            return ret

        current = buf[0]
        if not (current >> phy_bit) & 0x01:
            self.logger.info(f"{name} already enabled ({hex(OtpSecEnAddr)} = {hex(current)}), skip")
            return ErrType.OK

        byte_value = current & (~(1 << phy_bit) & 0xFF)
        self.logger.info(f"{hex(OtpSecEnAddr)}: {hex(current)} -> {hex(byte_value)}")

        ret = self.floader_handler.otp_write_physical_byte(OtpSecEnAddr, byte_value)
        if ret != ErrType.OK:
            self.logger.error(f"Fail to enable {name}: {ret}")

        return ret

    def burn_binary(self, image_path, image_info, enc_mode=None, iv=b"", key_map=b""):
        """Download a binary image per protocol spec section 3.3.

        If enc_mode is not None and != META_ENC_MODE_NONE:
          - Step 1: Sends WRITE Type=0x7F (meta data with enc_mode, iv, key_map) + SENSE
          - Steps 2-5: Erase, write with encrypted type (0x8X), verify checksum
        Otherwise runs the standard raw download flow.
        iv and key_map are TBD fields per the spec; pass empty bytes until finalized.
        """
        encrypt = (enc_mode is not None) and (enc_mode != META_ENC_MODE_NONE)

        if encrypt:
            self.logger.info(f"Binary download with encryption: enc_mode={enc_mode}")
            ret = self.floader_handler.write_meta_data(enc_mode, iv, key_map)
            if ret != ErrType.OK:
                self.logger.error(f"Meta data write fail: {ret}")
                return ret
        else:
            self.logger.info(f"Binary download without encryption")

        return self._download_image(image_path, image_info, write_enc=encrypt)

    def post_process(self):
        ret = ErrType.OK

        post_process_str = self.setting.post_process.strip().upper()
        try:
            next_op = NextOpType[post_process_str]
            self.logger.debug(f"Next option: {next_op}")
        except KeyError:
            self.logger.error(f"No matching enum found for {post_process_str}")
            next_op = NextOpType.NONE

        if next_op != NextOpType.NONE:
            if next_op == NextOpType.RESET:
                self.logger.debug(f"Reset device with WDG")

            ret = self.floader_handler.next_operation(next_op, 0)
            if ret != ErrType.OK:
                self.logger.warning(f"Next option {next_op} fail: {ret}")

        # reset device with dtr/rts
        if (next_op == NextOpType.RESET) and (not self.is_usb) and (self.setting.auto_reset_device_with_dtr_rts != 0):
            self.logger.debug(f"Reset device with DTR/RTS...")
            ret = self.auto_reset_device()
            if ret != ErrType.OK:
                self.logger.warning(f"Reset device with DTR/RTS fail: {ret}")

        return ret

    def is_flash_session(self):
        """A download / erase session on flash, as opposed to a RAM one. Known before
        connecting; whether the flash is NOR or NAND is only known after QUERY."""
        return self.memory_type != MemoryInfo.PARTITION_TYPE_RAM

    def device_flash_type(self):
        """Flash type (MemoryInfo.MEMORY_TYPE_NOR / MEMORY_TYPE_NAND) reported by the device."""
        return MemoryInfo.MEMORY_TYPE_NAND if self.device_info.is_boot_from_nand() else MemoryInfo.MEMORY_TYPE_NOR

    def check_protocol(self):
        """NAND access via UART may be disabled by setting; checked once the device reported
        its flash type, as the device profile does not tell NOR from NAND."""
        ret = ErrType.OK

        if self.is_flash_session() and self.device_info.is_boot_from_nand() and \
                (not self.is_usb) and (self.setting.disable_nand_access_with_uart == 1):
            self.logger.error(
                f"NAND access via UART is not allowed, please check the COM port and make sure the device profile matches the attached device!")
            ret = ErrType.SYS_PROTO

        return ret

    def enable_auto_flash_type_detect(self):
        # Only a download or erase session on FLASH may switch the flash type and program its
        # boot select OTP: RAM / SECOND FLASH do not need it, and the OTP write is permanent.
        # The setting is ignored on ICs that do not support it: plain flow.
        self.auto_flash_type_detect_enabled = bool(self.setting.auto_flash_type_detect) and \
            (self.memory_type == MemoryInfo.PARTITION_TYPE_FLASH) and \
            self.is_auto_flash_type_detect_supported(self.profile_info)

    def check_protocol_for_download(self):
        # The NAND-via-UART check needs the flash type reported by the device, see check_protocol()
        self.enable_auto_flash_type_detect()
        return True

    def to_protocol_memory_type(self, partition_type):
        """Floader memory type of a device profile partition type, see MemoryInfo.to_protocol_memory_type()."""
        return MemoryInfo.to_protocol_memory_type(partition_type, self.device_flash_type())

    def resolve_image(self, image_info):
        """Return a copy of a device profile image for the floader requests: memory_type is
        the floader memory type and start/end_address the device addresses (NAND physical
        offset from 0). The profile image is left unchanged."""
        resolved = deepcopy(image_info)
        resolved.memory_type = self.to_protocol_memory_type(image_info.memory_type)
        resolved.start_address = MemoryInfo.to_device_address(image_info.start_address, resolved.memory_type)
        resolved.end_address = MemoryInfo.to_device_address(image_info.end_address, resolved.memory_type)
        return resolved

    def _nand_layout_end_address(self, start, image_end):
        """Highest end address of the flash layout partitions overlapping [start, image_end),
        or None when the image overlaps no partition."""
        end = None
        for part in self.profile_info.images:
            if part.memory_type != MemoryInfo.PARTITION_TYPE_FLASH:
                continue
            if part.start_address < image_end and part.end_address > start:
                end = part.end_address if end is None else max(end, part.end_address)
        return end

    def fit_single_image_to_layout(self):
        """NAND requires a block aligned end address and skips bad blocks inside the
        partition, so the start + file size end of a single image is neither aligned nor
        leaves room for bad blocks: extend it to the covered layout partitions. Only on
        NAND, which is known after QUERY."""
        if (not self.download_img_info) or (not self.device_info.is_boot_from_nand()):
            return ErrType.OK

        for image_info in self.download_img_info:
            if (not getattr(image_info, "end_from_image_size", False)) or \
                    (image_info.memory_type != MemoryInfo.PARTITION_TYPE_FLASH):
                continue
            layout_end = self._nand_layout_end_address(image_info.start_address, image_info.end_address)
            if layout_end is None or layout_end < image_info.end_address:
                self.logger.error(f"NAND image 0x{image_info.start_address:08X}-0x{image_info.end_address:08X} "
                                  f"does not fit in the profile layout")
                return ErrType.SYS_PARAMETER
            image_info.end_address = layout_end
            image_info.end_from_image_size = False
        return ErrType.OK

    def resolve_erase_info(self):
        """Convert the erase range from the device profile partition type and address to the
        floader memory type and device address, once the device reported its flash type.
        The profile erase range is kept, so that a second prepare() converts it again."""
        if self.erase_info is None:
            return ErrType.OK

        if not hasattr(self, "_profile_erase_info"):
            self._profile_erase_info = self.erase_info
        profile_erase = self._profile_erase_info
        try:
            self.erase_info = self.resolve_image(profile_erase)
        except ValueError as err:
            self.logger.error(f"Invalid erase range: {err}")
            return ErrType.SYS_PARAMETER
        return ErrType.OK

    def _process_image(self, img_name):
        if img_name.strip().startswith(("A:", "B:")):
            img_name = img_name.split(":")[1].split("(")[0].strip()
        if img_name.endswith(".dtb"):
            img_path_files = os.listdir(self.image_path)
            for img_f in img_path_files:
                self.logger.debug(img_f)
                if img_f.endswith(".dtb") and os.path.isfile(os.path.join(self.image_path, img_f)):
                    img_name = img_f
                    break
            else:
                img_name = None

        return img_name

    def verify_images(self):
        ret = ErrType.OK
        image_selected = False

        all_images = self.profile_info.images
        if self.download_img_info:
            all_images = self.download_img_info

        for image_info in all_images:
            if not image_info.mandatory:
                continue
            if not self.download_img_info:
                image_name = self._process_image(image_info.image_name)
                if image_name is None:
                    self.logger.error(f"Cannot find a valid {image_name} for download")
                    ret = ErrType.SYS_PARAMETER
                    break
                image_path = os.path.realpath(os.path.join(self.image_path, image_name))
            else:
                image_name = os.path.basename(image_info.image_name)
                image_path = image_info.image_name

            if not os.path.exists(image_path):
                self.logger.error(f"Image file {image_name} dose not exist: {image_path}")
                ret = ErrType.SYS_PARAMETER
                break

            if image_info.start_address < 0:
                self.logger.error(f"Start address is not valid specified for image {image_name}")
                ret = ErrType.SYS_PARAMETER
                break
            if image_info.end_address < 0:
                self.logger.error(f"End address is not valid specified for image {image_name}")
                ret = ErrType.SYS_PARAMETER
                break
            if image_info.start_address >= image_info.end_address:
                self.logger.error(
                    f"Invalid address range {image_info.start_address}-{image_info.end_address} for {image_name}")
                ret = ErrType.SYS_PARAMETER
                break
            image_size = os.path.getsize(image_path)
            if image_size > (image_info.end_address - image_info.start_address):
                self.logger.error(
                    f"Image file {image_path} is too large for {image_name}, please adjust the memory layout")
                ret = ErrType.SYS_PARAMETER
                break

            is_start_address_in_ram = self.profile_info.is_ram_address(image_info.start_address)
            is_end_address_in_ram = self.profile_info.is_ram_address(image_info.end_address)
            if (((not self.is_flash_session()) and (
                    (not is_start_address_in_ram) or (not is_end_address_in_ram))) or
                    (self.is_flash_session() and (image_info.memory_type != MemoryInfo.PARTITION_TYPE_RAM) and (
                            is_start_address_in_ram or is_end_address_in_ram))):
                self.logger.error(
                    f"Invalid address range {image_info.start_address}-{image_info.end_address} for {image_name}")
                ret = ErrType.SYS_PARAMETER
                break
            if not is_start_address_in_ram:
                self.is_all_ram = False

            image_selected = True
        else:
            if not image_selected:
                self.logger.warning(f"No image selected!")
                ret = ErrType.SYS_PARAMETER

        return ret

    def post_verify_images(self):
        ret = self.fit_single_image_to_layout()
        if ret != ErrType.OK:
            return ret

        max_addr = self.profile_info.flash_start_address + self.device_info.flash_capacity
        image_dowload_list = self.download_img_info if self.download_img_info else self.profile_info.images
        for image_info in image_dowload_list:
            if not image_info.mandatory:
                continue
            # SECOND FLASH is another flash than the one QUERY reports, not checked against it
            if image_info.memory_type == MemoryInfo.PARTITION_TYPE_FLASH:
                if (image_info.start_address > max_addr) or (image_info.end_address > max_addr):
                    self.logger.error(f"Invalid layout, image {image_info.image_name} address overflow")
                    ret = ErrType.SYS_OVERRANGE
                    break
                if self.device_info.is_boot_from_nand():
                    block_size = self.device_info.flash_block_size()
                    end = image_info.end_address
                    start_misaligned = (image_info.start_address % block_size) != 0
                    end_misaligned = (end % block_size) != 0 and ((end + 1) % block_size) != 0
                    if start_misaligned or end_misaligned:
                        self.logger.error(f"{image_info.image_name} address range not aligned")
                        ret = ErrType.SYS_PARAMETER
                        break
        return ret

    def validate_config_for_erase(self):
        ret = ErrType.OK

        if self.erase_info:
            # Address range in the device profile layout (NOR and NAND based at 0x08000000);
            # erase_info holds the device address after resolve_erase_info()
            profile_erase = getattr(self, "_profile_erase_info", self.erase_info)
            if (not self.is_flash_session()) and (not self.profile_info.is_ram_address(profile_erase.start_address)):
                self.logger.error(f"Invalid RAM start address: {hex(profile_erase.start_address)}")
                ret = ErrType.SYS_PARAMETER
                return ret
            elif self.is_flash_session() and (not self.profile_info.is_flash_address(profile_erase.start_address)):
                self.logger.error(f"Invalid start address: {hex(profile_erase.start_address)}")
                ret = ErrType.SYS_PARAMETER
                return ret

            if self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_RAM:
                self.logger.info(f"RAM erase: start address={hex(self.erase_info.start_address)}, size={self.erase_info.size_in_kbyte}KB.")
            elif self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_NOR:
                if not self.is_address_block_aligned(self.erase_info.start_address):
                    self.logger.warning(f"NOR flash start address should be aligned to {FlashUtils.NorDefaultBlockSize.value}B.")
                    ret = ErrType.SYS_PARAMETER
                    return ret
                if (self.erase_info.size_in_kbyte != 0xFFFFFFFF) and (not self.is_address_block_aligned(self.erase_info.size_in_byte())):
                    self.logger.warning(f"NOR flash erase size should be aligned to {FlashUtils.NorDefaultBlockSize.value}B.")
                    ret = ErrType.SYS_PARAMETER
                    return ret
                self.logger.info(f"NOR flash erase: start address={hex(self.erase_info.start_address)}, size={self.erase_info.size_in_kbyte}KB.")
            else:
                if not self.is_address_block_aligned(self.erase_info.start_address):
                    self.logger.warning(f"NAND flash start address should be block size aligned!")
                    ret = ErrType.SYS_PARAMETER
                    return ret
                if not self.is_address_block_aligned(self.erase_info.end_address):
                    self.logger.warning(f"NAND flash end address should be block size aligned!")
                    ret = ErrType.SYS_PARAMETER
                    return ret
                if (self.erase_info.end_address <= self.erase_info.start_address):
                    self.logger.warning(f"NAND flash start address should be less than end address!")
                    ret = ErrType.SYS_PARAMETER
                    return ret

                self.logger.info(f"NAND flash erase: start address={hex(profile_erase.start_address)}, "
                                 f"end address={hex(profile_erase.end_address)} "
                                 f"(physical {hex(self.erase_info.start_address)}-{hex(self.erase_info.end_address)})")

        return ret

    def is_address_block_aligned(self, address):
        ret = False

        if self.device_info:
            block_size = self.device_info.flash_block_size()
            ret = ((address % block_size) == 0)

        return ret

    def post_validate_config_for_erase(self):
        ret = ErrType.OK

        if self.erase_info and (self.erase_info.memory_type != MemoryInfo.MEMORY_TYPE_RAM):
            if not self.is_address_block_aligned(self.erase_info.start_address):
                ret = ErrType.SYS_PARAMETER
                self.logger.warning(
                    f"Flash start address should be aligned to block size {self.device_info.flash_block_size() // 1024}KB")
            if self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND and (
                    not self.is_address_block_aligned(self.erase_info.end_address)):
                ret = ErrType.SYS_PARAMETER
                self.logger.warning(
                    f"Flash end address should be aligned to block size {self.device_info.flash_block_size() // 1024}KB")
            if self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_NOR and (
                    not self.is_address_block_aligned(self.erase_info.size_in_byte())):
                ret = ErrType.SYS_PARAMETER
                self.logger.warning(
                    f"Flash size should be aligned to block size {self.device_info.flash_block_size() // 1024}KB")
        return ret

    def calculate_checksum(self, image):
        with open(image, 'rb') as stream:
            img_content = stream.read()
        img_len = len(img_content)
        img_arr = list(img_content)
        chksum = 0
        offset = 0
        while (img_len - offset) > 3:
            chksum += (img_arr[offset + 0] | (img_arr[offset + 1] << 8) | (img_arr[offset + 2] << 16) | (
                    img_arr[offset + 3] << 24))
            offset += 4

        tmp = 0
        while (img_len - offset - tmp) > 0:
            chksum += img_arr[offset + tmp] << (8 * tmp)
            tmp += 1

        chksum = chksum & 0xffffffff
        return chksum

    def _erase_empty_partitions(self):
        """Erase the all-FF partitions of a split merged image, which are not programmed.
        The partitions hold profile addresses: converted to the device address of the flash
        type the device reports (NAND physical offset from 0)."""
        ret = ErrType.OK
        flash_type = self.device_flash_type()
        for profile_start, profile_end in self._empty_partitions:
            if self.is_cancelled():
                return ErrType.SYS_CANCEL
            self.logger.info(f"Erase empty partition 0x{profile_start:08X}-0x{profile_end:08X}")
            start = MemoryInfo.to_device_address(profile_start, flash_type)
            end = MemoryInfo.to_device_address(profile_end, flash_type)
            if flash_type == MemoryInfo.MEMORY_TYPE_NAND:
                ret = self.floader_handler.erase_flash(MemoryInfo.MEMORY_TYPE_NAND, start, end, end - start,
                                                       nand_erase_timeout_in_second(end - start,
                                                                                    self.device_info.flash_block_size()),
                                                       sense=True)
                # Bad blocks are skipped and the following blocks are still erased
                if ret in (ErrType.DEV_NAND_BAD_BLOCK, ErrType.DEV_NAND_WORN_BLOCK):
                    ret = ErrType.OK
            else:
                ret = self.floader_handler.erase_flash(MemoryInfo.MEMORY_TYPE_NOR, start, end, end - start,
                                                       nor_erase_timeout_in_second(
                                                           divide_then_round_up(end - start, 1024)),
                                                       sense=True)
            if ret != ErrType.OK:
                self.logger.error(f"Erase empty partition 0x{profile_start:08X}-0x{profile_end:08X} fail: {ret}")
                break
        return ret

    def _erase_flash_chip_nand(self):
        block_size = self.device_info.flash_block_size()
        total_capacity = self.device_info.flash_capacity
        addr = 0  # NAND physical addresses start at 0
        while addr < total_capacity:
            if self.is_cancelled():
                return ErrType.SYS_CANCEL
            ret = self.floader_handler.erase_flash(
                MemoryInfo.MEMORY_TYPE_NAND,
                addr,
                addr + block_size,
                block_size,
                nand_erase_timeout_in_second(block_size, block_size),
                sense=True,
            )
            if ret == ErrType.OK:
                self.logger.debug(f"NAND chip erase: 0x{format(addr, '08X')} OK")
            elif ret == ErrType.DEV_NAND_BAD_BLOCK:
                self.logger.info(f"NAND chip erase: 0x{format(addr, '08X')} skipped (bad block)")
                ret = ErrType.OK
            elif ret == ErrType.DEV_NAND_WORN_BLOCK:
                self.logger.info(f"NAND chip erase: 0x{format(addr, '08X')} skipped (worn block)")
                ret = ErrType.OK
            else:
                self.logger.error(f"NAND chip erase: 0x{format(addr, '08X')} failed: {ret}")
                break
            addr += block_size
        if ret == ErrType.OK:
            self.logger.info("NAND chip erase done")
        return ret

    def erase_flash_chip(self):
        self.logger.info(f"Chip erase start")  # customized, do not modify
        if self.device_info.is_boot_from_nand():
            ret = self._erase_flash_chip_nand()
        elif self.is_flash_session():
            ret = self.floader_handler.erase_flash(MemoryInfo.MEMORY_TYPE_NOR, RtkDeviceProfile.DEFAULT_FLASH_START_ADDR,
                                                   0, 0xFFFFFFFF,
                                                   nor_erase_timeout_in_second(0xFFFFFFFF),
                                                   sense=True, force=False)
        else:
            # Chip erase is defined for flash only: do not erase the NOR chip for e.g. RAM
            self.logger.error(f"Chip erase is not supported for memory type {self.memory_type}")
            ret = ErrType.SYS_PARAMETER
        self.logger.info(f"Chip erase end")
        return ret

    def download_images(self):
        try:
            return self._download_images()
        finally:
            # Deferred header state only lives for one download run
            self._hdr_commit = None
            self._pending_checksums = []
            self._rsip_meta_cache = {}

    def _rsip_meta(self, img_path, enc_mode_hint=RSIP_ENC_MODE_NONE, rsip_iv_hint=None):
        """build_rsip_meta() once per image and hint in a download run: it is needed by the header
        commit check, the download and the image1 hint cache. Reset with each run, as the images may change."""
        key = (img_path, enc_mode_hint, rsip_iv_hint)
        if key not in self._rsip_meta_cache:
            self._rsip_meta_cache[key] = build_rsip_meta(img_path, enc_mode_hint=enc_mode_hint, rsip_iv_hint=rsip_iv_hint)
        return self._rsip_meta_cache[key]

    def _plan_images(self):
        """The images to download (or verify) in order: (image_info, image path, from
        download_img_info), image_info resolved to the floader memory type and device
        address. Splits a merged single image by the layout. Returns (ret, planned)."""
        # Split a merged single image into per-partition segments so the all-FF
        # padding between/after partitions is skipped instead of being programmed.
        self._empty_partitions = []
        self.expand_merged_image()

        # Collect (image_info, path, from_download_img_info) before any flash access so
        # the deferred header commit can be prepared before chip erase.
        planned = []
        if self.download_img_info:
            for image_info in self.download_img_info:
                # Not selected for download, as verify_images() skips it too
                if not image_info.mandatory:
                    self.logger.debug(f"Skip {image_info.image_name}: not mandatory")
                    continue
                img_path = image_info.image_name
                image_info.image_name = os.path.basename(img_path)
                planned.append((image_info, img_path, True))
        else:
            is_area_A = False
            is_area_B = False
            for image_info in self.profile_info.images:
                if not image_info.mandatory:
                    continue
                img_name = image_info.image_name
                if img_name.strip().startswith(("A:", "a_")):
                    is_area_A = True
                elif img_name.strip().startswith(("B:", "b_")):
                    is_area_B = True

                if is_area_A and is_area_B:
                    self.logger.error(f"NOT support both A and B download at the same time")
                    return ErrType.SYS_PARAMETER, []

                img_name = self._process_image(img_name)
                planned.append((image_info, os.path.realpath(os.path.join(self.image_path, img_name)), False))

        # Convert the device profile partitions to the floader memory type and device address
        # (NAND physical offset from 0) once, so the erase / write / checksum requests below
        # take them as is. The download works on these copies, the profile is left unchanged.
        try:
            planned = [(self.resolve_image(image_info), img_path, from_img_info)
                       for image_info, img_path, from_img_info in planned]
        except ValueError as err:
            self.logger.error(f"Invalid image layout: {err}")
            return ErrType.SYS_PARAMETER, []
        return ErrType.OK, planned

    def _download_images(self):
        ret, planned = self._plan_images()
        if ret != ErrType.OK:
            return ret

        self._hdr_commit = None
        self._pending_checksums = []
        if not self.setting.dis_boot_guard_burn:
            ret = self._prepare_header_commit(planned)
            if ret != ErrType.OK:
                return ret

        # support chip erase
        if self.chip_erase and self.is_flash_session():
            ret = self.erase_flash_chip()
            if ret != ErrType.OK:
                self.logger.error(f"Chip erase fail")
                return ret
        elif self._empty_partitions:
            # Already erased by the chip erase otherwise
            ret = self._erase_empty_partitions()
            if ret != ErrType.OK:
                return ret

        # Cache image1's RSIP params so image3 (which inherits from image1 and has
        # no embedded manifest) can reuse them.  image1 is typically boot.bin and
        # is processed first in the image list.
        _image1_enc_mode = RSIP_ENC_MODE_NONE
        _image1_rsip_iv  = None

        for image_info, img_path, from_img_info in planned:
            img_label = self._image_log_label(image_info) if from_img_info else image_info.image_name
            self.logger.info(f"{img_label} download...")
            if from_img_info:
                ret = self._download_image_with_rsip(
                    img_path, image_info,
                    enc_mode_hint=_image1_enc_mode,
                    rsip_iv_hint=_image1_rsip_iv)

                # After processing image1 (boot.bin), save its enc_mode and rsip_iv.
                # Peek at the manifest to populate the cache without duplicating download logic.
                if _image1_enc_mode == RSIP_ENC_MODE_NONE:
                    _enc, _iv, _meta, _regions = self._rsip_meta(img_path)
                    if _enc != RSIP_ENC_MODE_NONE and _iv is not None:
                        _image1_enc_mode = _enc
                        _image1_rsip_iv  = _iv
            else:
                ret = self._download_image_with_rsip(img_path, image_info)

            if ret != ErrType.OK:
                self.logger.info(f"{img_label} download fail: {ret}")
                return ret

        if self._hdr_commit is not None:
            ret = self._finish_header_commit()

        if ret == ErrType.OK:
            self.logger.info("All images download done")

        return ret

    def _prepare_header_commit(self, planned):
        """Back up the head of the image at the flash start address, which is
        programmed last by _finish_header_commit(). planned holds the resolved images:
        floader memory type and device address."""
        flash_type = self.device_flash_type()
        flash_start = MemoryInfo.to_device_address(self.profile_info.flash_start_address, flash_type)
        entry = next((e for e in planned if e[0].start_address == flash_start and
                      e[0].memory_type == flash_type), None)
        if entry is None:
            self.logger.warning(f"Boot guard burn: no image at {hex(self.profile_info.flash_start_address)}, download normally")
            return ErrType.OK

        image_info, img_path, _ = entry
        is_nand = (image_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND)
        if is_nand:
            # NAND must be programmed page by page in ascending order inside a block, so the
            # whole first block is deferred; the first page is only read for the blank check.
            length = self.device_info.flash_page_size
        else:
            if not self.device_info.supports_short_write():
                version = self.device_info.cmd_set_version
                self.logger.error(f"Boot guard burn requires flashloader CmdSetVersion >= 2.1 "
                                  f"(current {(version >> 8) & 0xFF}.{version & 0xFF}), please update flashloader")
                return ErrType.SYS_PROTO
            length = HEADER_DEFER_LEN_NOR

            # The deferred NOR header is committed as plaintext, so it must not be in an RSIP region
            enc_mode, _, rsip_meta, rsip_regions = self._rsip_meta(img_path)
            if (enc_mode != RSIP_ENC_MODE_NONE and rsip_meta is not None and
                    any(self._addr_in_rsip_region(off, rsip_regions) for off in range(0, length, 4))):
                self.logger.error(f"Boot guard burn: first {length}B of {os.path.basename(img_path)} "
                                  f"are in an RSIP region, cannot defer header")
                return ErrType.SYS_PARAMETER

        file_offset = getattr(image_info, "file_offset", 0) or 0
        try:
            with open(img_path, 'rb') as stream:
                stream.seek(file_offset)
                data = stream.read(length)
        except OSError as err:
            self.logger.error(f"Boot guard burn: read {img_path} fail: {err}")
            return ErrType.SYS_PARAMETER
        data += FlashUtils.FlashWritePaddingData.value.to_bytes(1, "little") * (length - len(data))

        if data == b'\xff' * length:
            self.logger.info(f"Boot guard burn: header at {hex(self.profile_info.flash_start_address)} is blank, download normally")
            return ErrType.OK

        self._hdr_commit = {
            "image_info": image_info,
            "address": image_info.start_address,
            "data": data,
            "is_nand": is_nand,
            # NAND only, filled by _download_image(): pages of the deferred block,
            # the WRITE type they use and the RSIP META of the image
            "pages": [],
            "write_mem_type": image_info.memory_type,
            "rsip_meta": None,
        }
        if is_nand:
            self.logger.info(f"Header deferred: {hex(self.profile_info.flash_start_address)}, "
                             f"first block {self.device_info.flash_block_size() // 1024}KB (NAND)")
        else:
            self.logger.info(f"Header deferred: {hex(self.profile_info.flash_start_address)}, {length}B (NOR)")
        return ErrType.OK

    def _finish_header_commit(self):
        """Verify every other image, then commit the deferred header, then verify the
        image that holds it, so the device only becomes bootable once all other images
        are known good."""
        commit_info = self._hdr_commit["image_info"]
        commit_check = None
        for check in self._pending_checksums:
            if check["image_info"] is commit_info:
                commit_check = check
                continue
            ret = self._verify_image_checksum(**check)
            if ret != ErrType.OK:
                self.logger.error("Header commit skipped: image checksum fail")
                return ret

        if commit_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND:
            ret = self._commit_nand_first_block(commit_info)
        else:
            ret = self._commit_nor_header(commit_info)
        if ret != ErrType.OK:
            return ret

        if commit_check is not None:
            ret = self._verify_image_checksum(**commit_check)
        return ret

    def _commit_nor_header(self, commit_info):
        mem_type = commit_info.memory_type
        address = self._hdr_commit["address"]
        data = self._hdr_commit["data"]

        # Move the WRITE cursor back to the header without erasing (FS_ERASE size 0)
        ret = self.floader_handler.erase_flash(mem_type, address, address, 0, nor_erase_timeout_in_second(0), sense=True)
        if ret == ErrType.OK:
            ret = self.floader_handler.write(mem_type, data, len(data), address,
                                             FlashUtils.MinFlashProcessTimeoutInSecond.value, need_sense=True)
        if ret != ErrType.OK:
            self.logger.error(f"Header commit fail: {ret}")
            return ret
        self.logger.info(f"Header commit: {hex(address)} {len(data)}B OK")
        return ErrType.OK

    def _commit_nand_first_block(self, commit_info):
        """Program the deferred NAND block from its first page in ascending order. The
        block was erased and left blank by the first pass, so it is not erased again."""
        mem_type = commit_info.memory_type
        address = self._hdr_commit["address"]
        pages = self._hdr_commit["pages"]
        write_mem_type = self._hdr_commit["write_mem_type"]
        rsip_meta = self._hdr_commit["rsip_meta"]
        block_size = self.device_info.flash_block_size()
        move_timeout = nand_erase_timeout_in_second(0, block_size)
        write_timeout = nand_program_timeout_in_second(block_size, self.device_info.flash_page_size) + \
            FlashUtils.NandBlockEraseTimeoutInSeconds.value

        ret = ErrType.OK
        if rsip_meta is not None:
            # Later images replaced the META; restore this image's regions and its
            # partition base, which the first FS_ERASE after META registers.
            ret = self.floader_handler.write_meta_data(rsip_meta=rsip_meta)
            if ret == ErrType.OK and address != commit_info.start_address:
                ret = self.floader_handler.erase_flash(mem_type, commit_info.start_address, commit_info.start_address,
                                                       0, move_timeout, sense=True)
        # Move the WRITE cursor back to the deferred block without erasing (FS_ERASE size 0)
        if ret == ErrType.OK:
            ret = self.floader_handler.erase_flash(mem_type, address, address, 0, move_timeout, sense=True)
        for idx, (page_addr, page_data) in enumerate(pages):
            if ret != ErrType.OK:
                break
            ret = self.floader_handler.write(write_mem_type, page_data, len(page_data), page_addr, write_timeout,
                                             need_sense=(idx == len(pages) - 1))
        if ret != ErrType.OK:
            self.logger.error(f"Header commit fail: {ret}")
            return ret
        self.logger.info(f"Header commit: {hex(address)} {len(pages)} pages OK")
        return ErrType.OK

    def _image_log_label(self, image_info) -> str:
        """Return the image base name for logging, tagged with its address range when
        the image is a per-partition segment of a split merged image (e.g.
        image_all.bin). Segments share one file name, so the range makes each read as
        a distinct region instead of looking like the same file programmed repeatedly.
        Regular images (no ``file_offset``) keep their plain name."""
        name = os.path.basename(image_info.image_name)
        if hasattr(image_info, "file_offset"):
            # image_info holds the device address (NAND physical offset), show the profile
            # address as the layout and the Image info log do
            start = MemoryInfo.to_profile_address(image_info.start_address, image_info.memory_type)
            end = MemoryInfo.to_profile_address(image_info.end_address, image_info.memory_type)
            return f"{name} [0x{start:08X}-0x{end:08X}]"
        return name

    def _download_image_with_rsip(self, img_path: str, image_info,
                                   enc_mode_hint: int = 0,
                                   rsip_iv_hint: bytes = None) -> 'ErrType':
        """Download one image, sending RSIP META first if the partition is RSIP-encrypted.

        Parses the embedded manifest to determine whether RSIP is enabled and
        builds the META payload.  On non-RSIP partitions falls back to plain write.

        enc_mode_hint / rsip_iv_hint: used for image3 which inherits RSIP params
        from image1 (no embedded manifest).  Supply the values from image1.
        """
        is_ram = (image_info.memory_type == MemoryInfo.MEMORY_TYPE_RAM)
        if is_ram:
            # RAM partitions are never RSIP-encrypted
            return self._download_image(img_path, image_info, write_enc=False)

        enc_mode, rsip_iv, rsip_meta, rsip_regions = self._rsip_meta(
            img_path, enc_mode_hint=enc_mode_hint, rsip_iv_hint=rsip_iv_hint)

        if enc_mode == RSIP_ENC_MODE_NONE or rsip_meta is None:
            return self._download_image(img_path, image_info, write_enc=False)

        self.logger.info(
            f"RSIP enabled (enc_mode={enc_mode}), plaintext payload detected; sending META before download")
        ret = self.floader_handler.write_meta_data(rsip_meta=rsip_meta)
        if ret != ErrType.OK:
            self.logger.error(f"RSIP META send fail: {ret}")
            return ret

        return self._download_image(img_path, image_info, write_enc=True, rsip_regions=rsip_regions,
                                    rsip_meta=rsip_meta)

    def get_page_alligned_size(self, size, page_size):
        result = size

        if (size % page_size) != 0:
            result = (size // page_size + 1) * page_size

        return result

    def _get_actual_image_length(self, data, alignment=4):
        """Return the effective length of ``data`` after stripping the trailing
        padding (0xFF) bytes, rounded up to ``alignment``.

        Mirrors ``Uburn_GetActualImageLength`` in the 1-N MP image tool: scan from
        the end towards the start until the first non-0xFF byte is found, then keep
        everything from the beginning up to (and including) that byte."""
        padding = FlashUtils.FlashWritePaddingData.value

        # rstrip() runs in C: a byte by byte Python loop took ~90ms for the 1.2MB 0xFF tail of a
        # 2MB app partition, between the floader query and the first erase
        end = len(bytes(data).rstrip(bytes([padding])))

        if end == 0:
            return 0

        remainder = end % alignment
        if remainder != 0:
            end += alignment - remainder
        if end > len(data):
            end = len(data)

        return end

    def _compute_segment_valid_length(self, image_path, offset, length):
        """Read ``length`` bytes from ``image_path`` starting at ``offset`` and
        return the effective length after trimming the trailing 0xFF padding."""
        with open(image_path, 'rb') as stream:
            stream.seek(offset)
            data = stream.read(length)
        return self._get_actual_image_length(data)

    def expand_merged_image(self):
        """Split a single merged image (the ``-i`` case) into per-partition segments
        according to the device profile layout.

        A merged image (e.g. image_all.bin) may glue several firmware partitions
        together and pad the unused tail of each partition with 0xFF. Programming the
        whole blob wastes time writing that padding (including the all-FF gap between
        two merged firmwares). Here we cut the blob at the layout boundaries and, for
        each partition, trim the trailing 0xFF so only the meaningful data from the
        partition start up to the last non-FF byte is programmed."""
        if not self.download_img_info or len(self.download_img_info) != 1:
            return

        merged = self.download_img_info[0]
        if not getattr(merged, "split_by_layout", False):
            return

        image_path = merged.image_name
        try:
            file_size = os.path.getsize(image_path)
        except OSError as err:
            self.logger.debug(f"Cannot stat merged image {image_path}: {err}")
            return

        base = merged.start_address
        segments = []
        empty_partitions = []

        for part in self.profile_info.images:
            if not part.mandatory:
                continue
            # RAM and SECOND FLASH partitions are not part of a merged flash image.
            if part.memory_type != MemoryInfo.PARTITION_TYPE_FLASH:
                continue
            # Partition is fully below the image start address.
            if part.end_address <= base:
                continue

            seg_start = max(part.start_address, base)
            offset = seg_start - base
            if offset >= file_size:
                continue

            seg_len = part.end_address - seg_start
            avail = file_size - offset
            if seg_len > avail:
                seg_len = avail

            valid_length = self._compute_segment_valid_length(image_path, offset, seg_len)
            if valid_length <= 0:
                # Nothing to program, but erase it so that no old data (e.g. an old OTA image)
                # is left in a partition that is empty in the merged image
                self.logger.debug(
                    f"Empty (all-FF) partition 0x{seg_start:08X}-0x{part.end_address:08X}, erase only")
                empty_partitions.append((seg_start, part.end_address))
                continue

            seg = ImageInfo()
            seg.image_name = image_path
            seg.start_address = seg_start
            seg.end_address = part.end_address
            seg.memory_type = merged.memory_type
            seg.mandatory = True
            # NAND erases the whole partition before programming (as the 1-N MP image
            # tool does), NOR only touches the trimmed range unless the layout marks
            # the partition for a full erase.
            if self.device_info.is_boot_from_nand():
                seg.full_erase = True
            else:
                seg.full_erase = part.full_erase
            seg.description = part.description or os.path.basename(image_path)
            seg.file_offset = offset
            seg.valid_length = valid_length
            segments.append(seg)

        if segments:
            self.logger.debug(
                f"Merged image split into {len(segments)} partition segment(s) by profile layout")
            for seg in segments:
                self.logger.debug(
                    f"> 0x{seg.start_address:08X}-0x{seg.end_address:08X}: "
                    f"program {seg.valid_length}B of {seg.end_address - seg.start_address}B "
                    f"(file offset 0x{seg.file_offset:X})")
            self.download_img_info = segments
            self._empty_partitions = empty_partitions
        else:
            # The image does not line up with any layout partition (e.g. a custom
            # start address). Keep it as a single image but still trim its trailing
            # 0xFF padding so the tail padding is not programmed.
            valid_length = self._compute_segment_valid_length(image_path, 0, file_size)
            if 0 < valid_length < file_size:
                merged.file_offset = 0
                merged.valid_length = valid_length
                self.logger.info(
                    f"Merged image kept as one image; trim trailing padding to {valid_length}B")

    def _download_image(self, image_path, image_info, write_enc=False, rsip_regions=None, rsip_meta=None):
        ret = ErrType.OK

        page_size = self.device_info.flash_page_size
        block_size = self.device_info.flash_block_size()
        pages_per_block = self.device_info.flash_pages_per_block
        # None, not 0: a partition at device address 0 (SECOND FLASH) must erase its first block
        last_erase_addr = None
        next_erase_addr = 0
        checksum = 0
        write_timeout = 0
        is_ram = (image_info.memory_type == MemoryInfo.MEMORY_TYPE_RAM)
        padding_byte_val = self.setting.ram_download_padding_byte if is_ram else FlashUtils.FlashWritePaddingData.value
        padding_char = padding_byte_val.to_bytes(1, byteorder="little")

        # Boot guard burn: this image holds the deferred header. On NOR its first
        # HEADER_DEFER_LEN_NOR bytes go out as 0xFF; on NAND its first good block is skipped.
        # The checksum still covers the real data, which _finish_header_commit() writes.
        hdr_commit = getattr(self, "_hdr_commit", None)
        defer_header = (hdr_commit is not None) and (hdr_commit["image_info"] is image_info)

        write_mem_type = (image_info.memory_type | WRITE_TYPE_ENCRYPTED_BIT) if write_enc else image_info.memory_type
        if write_enc and rsip_regions:
            self.logger.info("RSIP page-level WRITE type enabled: region pages use 0x81, non-region pages use 0x01")
        start_time = datetime.now()

        try:
            file_size = os.path.getsize(image_path)
        except OSError as e:
            self.logger.error(f"Failed to get file size: {e}")
            return ErrType.SYS_PARAMETER

        # A segment of a merged image is described by a file offset and the effective
        # (trailing-FF trimmed) length to program. Fall back to the whole file when
        # these are not set so the regular single-image path is unchanged.
        file_offset = getattr(image_info, "file_offset", 0) or 0
        valid_length = getattr(image_info, "valid_length", None)
        if valid_length is None:
            img_length = file_size - file_offset
        else:
            img_length = valid_length

        aligned_img_length = self.get_page_alligned_size(img_length, page_size)

        self.logger.debug(
            f"Image download size={aligned_img_length}({img_length}), offset={hex(file_offset)}, "
            f"start_addr={hex(image_info.start_address)}, end_addr={hex(image_info.end_address)}")

        addr = image_info.start_address
        tx_sum = 0
        bytes_remaining = img_length

        def read_chunk():
            # Read the next page-sized chunk, bounded by the effective length so a
            # segment never reads into the following partition of a merged image.
            nonlocal bytes_remaining
            if bytes_remaining <= 0:
                return b''
            to_read = page_size if bytes_remaining >= page_size else bytes_remaining
            chunk = file_stream.read(to_read)
            bytes_remaining -= len(chunk)
            return chunk

        with open(image_path, 'rb') as file_stream:
            if file_offset:
                file_stream.seek(file_offset)
            # A RAM download on a NAND device also uses the NAND page/block flow: the page
            # size reported by QUERY is the NAND page size
            if ((image_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND) or (
                    is_ram and self.device_info.is_boot_from_nand())):

                write_timeout = nand_program_timeout_in_second(block_size,
                                                               page_size) + FlashUtils.NandBlockEraseTimeoutInSeconds.value

                is_last_page = False
                progress_int = 0

                while not is_last_page:
                    if self.is_cancelled():
                        ret = ErrType.SYS_CANCEL
                        break
                    if addr >= image_info.end_address:
                        self.logger.debug(f"Overrange target={hex(addr)}, end={hex(image_info.end_address)}")
                        ret = ErrType.SYS_OVERRANGE
                        break

                    ret = self.floader_handler.erase_flash(image_info.memory_type, addr, addr + block_size, block_size,
                                                           nand_erase_timeout_in_second(block_size, block_size),
                                                           sense=(not is_ram))
                    if ret in (ErrType.DEV_NAND_BAD_BLOCK, ErrType.DEV_NAND_WORN_BLOCK):
                        self.logger.info(
                            f"{'Bad' if ret == ErrType.DEV_NAND_BAD_BLOCK else 'Worn'} block: 0x{format(addr, '08X')}")
                        addr += self.device_info.flash_block_size()
                        next_erase_addr = addr
                        continue
                    elif ret != ErrType.OK:
                        break

                    next_erase_addr = addr + self.device_info.flash_block_size()

                    # Defer the first good block: it stays erased here and is programmed in
                    # ascending page order by _commit_nand_first_block(). Pages of a NAND
                    # block must not be programmed out of order.
                    defer_block = defer_header and tx_sum == 0
                    if defer_block:
                        hdr_commit["address"] = addr
                        hdr_commit["pages"] = []
                        hdr_commit["write_mem_type"] = write_mem_type
                        hdr_commit["rsip_meta"] = rsip_meta

                    i = 0
                    while i < pages_per_block:
                        if self.is_cancelled():
                            ret = ErrType.SYS_CANCEL
                            break
                        chunk_data = read_chunk()
                        read_len = len(chunk_data)

                        if read_len <= 0:
                            is_last_page = True
                        else:
                            if read_len < page_size:
                                is_last_page = True
                                chunk_data += padding_char * (page_size - read_len)

                            if tx_sum + page_size >= aligned_img_length:
                                is_last_page = True

                            need_sense = (is_last_page or (i == pages_per_block - 1))

                            if defer_block:
                                # The next block's FS_ERASE moves the WRITE cursor past this block
                                hdr_commit["pages"].append((addr, chunk_data))
                            else:
                                # May be queued on a remote server: the server writes a queued frame only after the
                                # ACK of the one before, so a frame is resent only if not accepted, as by send_request()
                                ret = self.floader_handler.write(write_mem_type, chunk_data,
                                                                 page_size, addr, write_timeout, need_sense=need_sense, queued=True)
                            if ret == ErrType.OK:
                                # 新的极速计算方式 (利用 C 语言层加速)
                                # '<' 代表小端模式，'I' 代表 unsigned int (4字节)
                                # len(chunk_data)//4 计算出有多少个整数
                                fmt = f'<{len(chunk_data) // 4}I'
                                checksum = (checksum + sum(struct.unpack(fmt, chunk_data))) & 0xFFFFFFFF

                                addr += page_size
                                tx_sum += page_size
                            else:
                                self.logger.error(f"Write to addr={format(addr, '08x')}, size={page_size} fail: {ret}")
                                break

                        if is_last_page:
                            break

                        i += 1

                    progress = int((tx_sum / aligned_img_length) * 100)
                    if int((progress) / 10) != progress_int:
                        progress_int += 1
                        self.logger.info(f"Programming progress: {progress}%")

                    if ret != ErrType.OK:
                        break

                if ret == ErrType.OK:
                    if image_info.full_erase and (next_erase_addr < image_info.end_address):
                        self.logger.debug(
                            f"Erase extra address range: {hex(next_erase_addr)}-{hex(image_info.end_address)}")
                        ret = self.floader_handler.erase_flash(image_info.memory_type, next_erase_addr,
                                                               image_info.end_address,
                                                               (image_info.end_address - next_erase_addr),
                                                               nand_erase_timeout_in_second(
                                                                   (image_info.end_address - next_erase_addr),
                                                                   block_size),
                                                               sense=True)
                        if ret in (ErrType.DEV_NAND_BAD_BLOCK, ErrType.DEV_NAND_WORN_BLOCK):
                            self.logger.debug(
                                f"{'Bad' if ret == ErrType.DEV_NAND_BAD_BLOCK else 'Worn'} block found in erase range "
                                f"{hex(next_erase_addr)}-{hex(image_info.end_address)}, skipped")
                            ret = ErrType.OK
                        elif ret != ErrType.OK:
                            self.logger.error(
                                f"Fail to erase range {hex(next_erase_addr)}-{hex(image_info.end_address)}: {ret}")

                    if tx_sum >= aligned_img_length:
                        if aligned_img_length < 1024:
                            self.logger.debug(f"Image download done: {aligned_img_length}bytes")
                        elif aligned_img_length < 1024 * 1024:
                            self.logger.debug(f"Image download done: {aligned_img_length // 1024}KB")
                        else:
                            self.logger.debug(
                                f"Image download done: {round(aligned_img_length / 1024 / 1024, 2)}MB")
                    else:
                        self.logger.warning(f"Image download uncompleted: {tx_sum}/{aligned_img_length}")

                    elapse_ms = round((datetime.now() - start_time).total_seconds() * 1000, 0)
                    kbps = aligned_img_length * 8 // elapse_ms
                    size_kb = aligned_img_length // 1024

                    _label = self._image_log_label(image_info)
                    if self.is_usb:
                        self.logger.info(
                            f"{_label} download done: {size_kb}KB / {elapse_ms}ms / {kbps / 1000}Mbps")
                    else:
                        self.logger.info(
                            f"{_label} download done: {size_kb}KB / {elapse_ms}ms / {kbps}Kbps")
            else:
                write_pages = 0
                progress_int = 0

                chunk_data = read_chunk()
                read_len = len(chunk_data)

                if read_len < page_size:
                    chunk_data += padding_char * (page_size - read_len)

                while read_len > 0:
                    if self.is_cancelled():
                        ret = ErrType.SYS_CANCEL
                        break
                    # Never program past the partition end: an image larger than its partition
                    # would overwrite the next one (NAND checks it the same way). The last page
                    # may pass end_address, as the data is padded to a page (end = start + file size)
                    if (not is_ram) and (addr >= image_info.end_address):
                        self.logger.error(f"Overrange target={hex(addr)}, end={hex(image_info.end_address)}")
                        ret = ErrType.SYS_OVERRANGE
                        break
                    if write_pages == 0:
                        if (addr % (64 * FlashUtils.NorDefaultPageSize.value)) == 0 and \
                                ((aligned_img_length - tx_sum >= 64 * FlashUtils.NorDefaultPageSize.value)):
                            block_size = 64 * FlashUtils.NorDefaultPageSize.value
                        elif (addr % (32 * FlashUtils.NorDefaultPageSize.value)) == 0 and \
                                ((aligned_img_length - tx_sum >= 32 * FlashUtils.NorDefaultPageSize.value)):
                            block_size = 32 * FlashUtils.NorDefaultPageSize.value
                        else:
                            block_size = 4 * FlashUtils.NorDefaultPageSize.value

                        pages_per_block = block_size // page_size
                        erase_addr = addr
                        write_timeout = FlashUtils.NorPageProgramTimeoutInSeconds.value * int(
                            max(self.setting.sense_packet_count, pages_per_block)) + nor_erase_timeout_in_second(
                            divide_then_round_up(block_size, 1024))

                        if erase_addr != last_erase_addr:
                            if self.chip_erase:
                                erase_size = 0
                            else:
                                erase_size = block_size
                            if (not is_ram) and (erase_addr % block_size) != 0:
                                self.logger.error(
                                    f"Flash erase address align error: addr {hex(erase_addr)} not aligned to block size {hex(block_size)}")
                                ret = ErrType.SYS_PARAMETER
                                break

                            ret = self.floader_handler.erase_flash(image_info.memory_type, erase_addr,
                                                                   erase_addr + block_size, erase_size,
                                                                   nor_erase_timeout_in_second(
                                                                       divide_then_round_up(block_size, 1024)))
                            if ret != ErrType.OK:
                                break

                            last_erase_addr = erase_addr
                            next_erase_addr = erase_addr + block_size

                    need_sense = ((((write_pages + 1) % self.setting.sense_packet_count) == 0) or
                                  (write_pages + 1 >= pages_per_block) or
                                  (tx_sum + page_size >= aligned_img_length))

                    # ── Per-page SENSE workaround ──────────────────────────────────
                    # Uncomment the line below if burst download is unreliable.
                    #
                    # Symptom: sporadic ERR_TIMEOUT (0xE2) or ERR_FAIL (0xE0) during
                    #   WRITE, especially on long bursts or encrypted images.
                    #
                    # Root cause: floader has FL_DEBUG_LOG_EN enabled (floader_debug.h),
                    #   which maps FL_DBG → FL_LOG.  FL_LOG disables IRQ for the whole
                    #   UART print (~300 µs/line >> the 16-byte RX FIFO fill time of
                    #   ~80 µs at 1.5 Mbps).  During a burst, the host keeps streaming
                    #   while the floader IRQ is masked → FIFO overflows → frame loss.
                    #
                    # Why this helps: per-page SENSE idles the host while floader
                    #   processes each page (including any debug print), so the IRQ-off
                    #   window never races the incoming stream.
                    #
                    # When to re-disable: after turning FL_DEBUG_LOG_EN off in
                    #   floader_debug.h and rebuilding the floader binary.  With debug
                    #   logging off the streaming path, burst mode is reliable.
                    #
                    # need_sense = True

                    # 写入
                    page_write_mem_type = write_mem_type
                    if write_enc and rsip_regions:
                        part_off = addr - image_info.start_address
                        if not self._addr_in_rsip_region(part_off, rsip_regions):
                            page_write_mem_type = image_info.memory_type
                    write_data = chunk_data
                    if defer_header and tx_sum == 0 and not is_ram:
                        write_data = padding_char * HEADER_DEFER_LEN_NOR + chunk_data[HEADER_DEFER_LEN_NOR:]
                    # NOR/RAM page: may be queued on a remote server, as written twice it gives the same data
                    ret = self.floader_handler.write(page_write_mem_type, write_data,
                                                     page_size, addr, write_timeout, need_sense=need_sense, queued=True)
                    if ret != ErrType.OK:
                        self.logger.info(f"Write to addr={hex(addr)} size={page_size} fail: {ret}")
                        break

                    write_pages += 1
                    if write_pages >= pages_per_block:
                        write_pages = 0

                    # 计算 Checksum
                    # '<' 代表小端模式，'I' 代表 unsigned int (4字节)
                    # len(chunk_data)//4 计算出有多少个整数
                    fmt = f'<{len(chunk_data) // 4}I'
                    checksum = (checksum + sum(struct.unpack(fmt, chunk_data))) & 0xFFFFFFFF

                    addr += page_size
                    tx_sum += page_size

                    progress = int((tx_sum / aligned_img_length) * 100)
                    if int((progress) / 10) != progress_int:
                        progress_int += 1
                        self.logger.info(f"Programming progress: {progress}%")

                    if tx_sum >= aligned_img_length:
                        if self.chip_erase:
                            erase_size = 0
                        else:
                            erase_size = image_info.end_address - next_erase_addr

                        if image_info.full_erase and (next_erase_addr < image_info.end_address):
                            self.logger.debug(
                                f"Erase extra address range: {hex(next_erase_addr)}-{hex(image_info.end_address)}")
                            ret = self.floader_handler.erase_flash(image_info.memory_type, next_erase_addr,
                                                                   image_info.end_address,
                                                                   erase_size,
                                                                   nor_erase_timeout_in_second(divide_then_round_up(
                                                                       (image_info.end_address - next_erase_addr), 1024)),
                                                                   sense=True)
                            if ret != ErrType.OK:
                                self.logger.warning(
                                    f"Fail to extra address range {hex(next_erase_addr)}-{hex(image_info.end_address)}")

                        if aligned_img_length < 1024:
                            self.logger.debug(f"Image download done: {aligned_img_length}bytes")
                        elif aligned_img_length < 1024 * 1024:
                            self.logger.debug(f"Image download done: {aligned_img_length // 1024}KB")
                        else:
                            self.logger.debug(f"Image download done: {round(aligned_img_length / 1024 / 1024, 2)}MB")

                        elapse_ms = round((datetime.now() - start_time).total_seconds() * 1000, 0)
                        kbps = aligned_img_length * 8 // elapse_ms
                        size_kb = aligned_img_length // 1024

                        _label = self._image_log_label(image_info)
                        if self.is_usb:
                            self.logger.info(
                                f"{_label} download done: {size_kb}KB / {elapse_ms}ms / {kbps / 1000}Mbps")
                        else:
                            self.logger.info(f"{_label} download done: {size_kb}KB / {elapse_ms}ms / {kbps}Kbps")

                        break

                    chunk_data = read_chunk()
                    read_len = len(chunk_data)

                    if read_len < page_size:
                        chunk_data += padding_char * (page_size - read_len)

            file_stream.close()

        if ret == ErrType.OK:
            check = {
                "image_path": image_path,
                "image_info": image_info,
                "aligned_img_length": aligned_img_length,
                "checksum": checksum,
                "write_enc": write_enc,
                "rsip_meta": rsip_meta,
            }
            if hdr_commit is not None:
                # Boot guard burn: verify only after all images are written
                self._pending_checksums.append(check)
            else:
                check["rsip_meta"] = None   # META for this image is still active on the device
                ret = self._verify_image_checksum(**check)

        return ret

    def _image_data_range(self, image_path, image_info):
        """(file offset, length) of the image bytes that _download_image() programs: a segment
        of a split merged image is its trailing-FF trimmed part, other images the whole file."""
        file_offset = getattr(image_info, "file_offset", 0) or 0
        valid_length = getattr(image_info, "valid_length", None)
        if valid_length is None:
            valid_length = os.path.getsize(image_path) - file_offset
        return file_offset, valid_length

    def verify_images_by_hash(self):
        """Verify the images in flash without download: the flashloader calculates the SHA-256
        of each image range (HASH, CmdSetVersion 2.3), compared with the SHA-256 of the image
        file. The images are planned as for the download. Not verified: RAM images (RAM does
        not keep them) and RSIP encrypted images (the flash holds the ciphertext).
        The digests are kept in verify_hash_results, one dict per hashed image: name (file name
        without extension, a segment of a split merged image with its address range), digest
        (hex, calculated by the flashloader), expected (hex, of the image file) and ok."""
        self.verify_hash_results = []
        if not self.device_info.supports_hash():
            version = self.device_info.cmd_set_version
            self.logger.error(f"Verify requires flashloader CmdSetVersion >= 2.3 "
                              f"(current {(version >> 8) & 0xFF}.{version & 0xFF}), please update flashloader")
            return ErrType.SYS_PROTO

        ret, planned = self._plan_images()
        if ret != ErrType.OK:
            return ret

        total = 0
        for image_info, img_path, _ in planned:
            total += self._image_data_range(img_path, image_info)[1]

        done = 0
        verified = []
        failed = []
        skipped = []
        # image3 has no manifest and inherits the RSIP params of image1, as in _download_images()
        image1_enc_mode = RSIP_ENC_MODE_NONE
        image1_rsip_iv = None
        self.logger.info("Image verify start...")  # customized, do not modify
        for image_info, img_path, from_img_info in planned:
            if self.is_cancelled():
                return ErrType.SYS_CANCEL
            img_label = self._image_log_label(image_info) if from_img_info else image_info.image_name
            file_offset, length = self._image_data_range(img_path, image_info)

            if image_info.memory_type == MemoryInfo.MEMORY_TYPE_RAM:
                self.logger.warning(f"{img_label}: RAM image, not verified")
                skipped.append(img_label)
                done += length
                continue
            if from_img_info:
                enc_mode, rsip_iv, rsip_meta, _ = self._rsip_meta(
                    img_path, enc_mode_hint=image1_enc_mode, rsip_iv_hint=image1_rsip_iv)
                if image1_enc_mode == RSIP_ENC_MODE_NONE:
                    enc1, iv1, _, _ = self._rsip_meta(img_path)
                    if enc1 != RSIP_ENC_MODE_NONE and iv1 is not None:
                        image1_enc_mode, image1_rsip_iv = enc1, iv1
            else:
                enc_mode, rsip_iv, rsip_meta, _ = self._rsip_meta(img_path)
            if enc_mode != RSIP_ENC_MODE_NONE and rsip_meta is not None:
                self.logger.warning(f"{img_label}: RSIP encrypted image, not verified")
                skipped.append(img_label)
                done += length
                continue
            if length <= 0:
                self.logger.info(f"{img_label}: empty, nothing to verify")
                continue

            with open(img_path, "rb") as stream:
                stream.seek(file_offset)
                data = stream.read(length)
            expected = hashlib.sha256(data).digest()
            ret, digest = self.floader_handler.hash(image_info.memory_type, image_info.start_address,
                                                    image_info.end_address, length, hash_timeout_in_second(length))
            if ret != ErrType.OK:
                self.logger.error(f"{img_label} verify fail: {ret}")
                return ret
            name = os.path.splitext(os.path.basename(image_info.image_name))[0]
            if from_img_info and hasattr(image_info, "file_offset"):
                name = f"{name}{img_label[len(os.path.basename(image_info.image_name)):]}"
            self.verify_hash_results.append({"name": name, "digest": digest.hex(), "expected": expected.hex(),
                                             "ok": digest == expected})
            if digest == expected:
                self.logger.info(f"{img_label} verify OK, SHA-256: {expected.hex()}")
                verified.append(img_label)
            else:
                self.logger.error(f"{img_label} verify FAIL, SHA-256 of image: {expected.hex()}, "
                                  f"of flash: {digest.hex()}")
                failed.append(img_label)
            done += length
            self.logger.info(f"Verify progress: {done * 100 // total if total else 100}%")

        self.logger.info(f"Image verify end: {len(verified)} OK, {len(failed)} FAIL, {len(skipped)} not verified")
        if failed:
            return ErrType.SYS_CHECKSUM
        if not verified:
            self.logger.error("No image verified")
            return ErrType.SYS_PARAMETER
        return ErrType.OK

    def _verify_image_checksum(self, image_path, image_info, aligned_img_length, checksum,
                               write_enc=False, rsip_meta=None):
        page_size = self.device_info.flash_page_size

        if rsip_meta is not None:
            # A deferred CHKSM runs after later images replaced the META; restore this
            # image's regions and partition base (FS_ERASE size 0 does not erase).
            ret = self.floader_handler.write_meta_data(rsip_meta=rsip_meta)
            if ret == ErrType.OK:
                if image_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND:
                    move_timeout = nand_erase_timeout_in_second(0, self.device_info.flash_block_size())
                else:
                    move_timeout = nor_erase_timeout_in_second(0)
                ret = self.floader_handler.erase_flash(image_info.memory_type, image_info.start_address,
                                                       image_info.start_address, 0, move_timeout, sense=True)
            if ret != ErrType.OK:
                self.logger.info(f"Checksum prepare fail: {ret}")
                return ret

        if image_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND:
            checksum_timeout = nand_checksum_timeout_in_second(aligned_img_length, None)
        else:
            checksum_timeout = nor_checksum_timeout_in_second(aligned_img_length)
        chksm_mode = "RSIP plaintext (device OTF-decrypt)" if write_enc else "plaintext (direct read)"
        self.logger.debug(
            f"Checksum verify: {image_info.image_name} len={aligned_img_length} "
            f"mode={chksm_mode}")
        ret, cal_checksum = self.floader_handler.checksum(image_info.memory_type, image_info.start_address,
                                                          image_info.end_address, aligned_img_length,
                                                          checksum_timeout)
        if ret == ErrType.OK:
            if cal_checksum != checksum:
                self.logger.info(f"Checksum fail: expect {hex(checksum)} get {hex(cal_checksum)}")
                ret = ErrType.SYS_CHECKSUM
                if image_info.memory_type != MemoryInfo.MEMORY_TYPE_NAND:
                    try:
                        import struct as _struct
                        rb_addr = image_info.start_address
                        rb_timeout = nor_checksum_timeout_in_second(page_size)
                        mismatch_count = 0
                        with open(image_path, 'rb') as rb_stream:
                            for pg in range(aligned_img_length // page_size):
                                expected = rb_stream.read(page_size)
                                if len(expected) < page_size:
                                    expected += b'\xff' * (page_size - len(expected))
                                r, rb_data = self.floader_handler.read(
                                    image_info.memory_type, rb_addr, page_size, rb_timeout)
                                if r == ErrType.OK and rb_data and len(rb_data) >= 4:
                                    if rb_data[:page_size] != expected:
                                        exp_w = _struct.unpack('<I', expected[:4])[0]
                                        got_w = _struct.unpack('<I', rb_data[:4])[0]
                                        self.logger.info(
                                            f"  Page {pg} @ {hex(rb_addr)}: expect={hex(exp_w)} got={hex(got_w)}")
                                        mismatch_count += 1
                                else:
                                    self.logger.info(f"  Page {pg} @ {hex(rb_addr)}: read failed: {r}")
                                    mismatch_count += 1
                                rb_addr += page_size
                        self.logger.info(
                            f"Readback: {mismatch_count}/{aligned_img_length // page_size} pages mismatch")
                    except Exception as e:
                        self.logger.debug(f"Readback diagnostic error: {e}")
            else:
                self.logger.info(
                    f"Checksum OK: tool={hex(checksum)}, device={hex(cal_checksum)}")
        else:
            self.logger.info(f"Checksum read fail: {ret}")

        return ret

    def erase_flash(self):
        ret = ErrType.OK

        if self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_NAND:
            erase_total_size = self.erase_info.end_address - self.erase_info.start_address
            erase_size = 0
            addr = self.erase_info.start_address
            while addr < self.erase_info.end_address:
                if self.is_cancelled():
                    return ErrType.SYS_CANCEL
                ret = self.floader_handler.erase_flash(self.erase_info.memory_type,
                                                       addr,
                                                       addr + self.device_info.flash_block_size(),
                                                       self.device_info.flash_block_size(),
                                                       nand_erase_timeout_in_second(self.device_info.flash_block_size(),
                                                                                    self.device_info.flash_block_size()),
                                                       sense=True)
                if ret == ErrType.OK:
                    erase_size += self.device_info.flash_block_size()
                    # TODO：update erase progress
                    # self.logger.info(f"Erase progress: {int()}")
                    self.logger.debug(
                        f"NAND erase address  ={hex(addr)}, size = {self.device_info.flash_block_size() / 1024}KB OK")
                elif ret == ErrType.DEV_NAND_BAD_BLOCK:
                    self.logger.warning(
                        f"NAND erase address = {hex(addr)} size = {self.device_info.flash_block_size() / 1024}KB skipped: bad block")
                    ret = ErrType.OK
                elif ret == ErrType.DEV_NAND_WORN_BLOCK:
                    self.logger.warning(
                        f"NAND erase address = {hex(addr)} size = {self.device_info.flash_block_size() / 1024}KB failed: mark warning block")
                    ret = ErrType.OK
                else:
                    self.logger.warning(
                        f"NAND erase address = {hex(addr)} size = {self.device_info.flash_block_size() / 1024}KB failed: {ret}")
                    break
                addr += self.device_info.flash_block_size()

            if ret == ErrType.OK:
                self.logger.info(f"Erase nand done")
        elif self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_NOR:
            if self.setting.erase_by_block != 0:
                addr = self.erase_info.start_address
                size_erased = 0
                while size_erased < self.erase_info.size_in_byte():
                    if self.is_cancelled():
                        return ErrType.SYS_CANCEL
                    if ((addr % (64 * FlashUtils.NorDefaultPageSize.value)) == 0) and \
                            ((
                                     self.erase_info.size_in_byte() - size_erased) >= 64 * FlashUtils.NorDefaultPageSize.value):
                        block_size = 64 * FlashUtils.NorDefaultPageSize.value
                    elif ((addr % (32 * FlashUtils.NorDefaultPageSize.value)) == 0) and \
                            ((
                                     self.erase_info.size_in_byte() - size_erased) >= 32 * FlashUtils.NorDefaultPageSize.value):
                        block_size = 32 * FlashUtils.NorDefaultPageSize.value
                    else:
                        block_size = 4 * FlashUtils.NorDefaultPageSize.value

                    need_sense = ((size_erased + block_size) >= self.erase_info.size_in_byte())
                    ret = self.floader_handler.erase_flash(self.erase_info.memory_type, addr, addr + block_size,
                                                           block_size,
                                                           nor_erase_timeout_in_second(
                                                               divide_then_round_up(block_size, 1024)),
                                                           sense=need_sense)
                    if ret != ErrType.OK:
                        break

                    addr += block_size
                    size_erased += block_size
                    # TODO：update erase progress
                    # self.logger.info(f"Erase Progress: {}")
            else:
                ret = self.floader_handler.erase_flash(self.erase_info.memory_type,
                                                       self.erase_info.start_address,
                                                       self.erase_info.end_address,
                                                       self.erase_info.size_in_byte(),
                                                       nor_erase_timeout_in_second(
                                                           divide_then_round_up(self.erase_info.size_in_byte(), 1024)),
                                                       sense=True)
                if ret == ErrType.OK:
                    self.logger.info(f"Erase nor done")
        elif self.erase_info.memory_type == MemoryInfo.MEMORY_TYPE_RAM:
            # FS_ERASE RAM only does memset when CONFIG byte0 bit4 is set, with the value of CONFIG byte2
            memset_en = (self.setting.program_config1 & CONFIG_RAM_MEMSET_EN) != 0
            memset_value = (self.setting.program_config1 >> CONFIG_RAM_MEMSET_VALUE_SHIFT) & CONFIG_RAM_MEMSET_VALUE_MASK
            if not memset_en:
                # The device would do nothing for FS_ERASE RAM, so do not send it
                if memset_value == 0:
                    self.logger.warning("RAM memset is not enabled (ProgramConfig1 bit4) and no memset value is set "
                                        "(ProgramConfig1 bits 23~16), skip the RAM erase")
                else:
                    self.logger.warning(f"RAM memset value 0x{memset_value:02X} is set but RAM memset is not enabled "
                                        f"(ProgramConfig1 bit4), skip the RAM erase")
                return ErrType.OK
            self.logger.info(f"Erase ram {hex(self.erase_info.start_address)}-{hex(self.erase_info.end_address)} "
                             f"with memset value 0x{memset_value:02X}")
            # memset 16MB ram, cost time: 0.01s
            ret = self.floader_handler.erase_flash(self.erase_info.memory_type,
                                                   self.erase_info.start_address,
                                                   self.erase_info.end_address,
                                                   self.erase_info.size_in_byte(),
                                                   self.setting.sync_response_timeout_in_second,
                                                   sense=True)
            if ret == ErrType.OK:
                self.logger.info("Erase ram done")
        else:
            # TBD
            pass

        return ret

    def read_logical_otp_byte(self, address):
        """Read one logical-OTP byte, instead of the whole LogicalEfuseLen map.
        The floader passes addr/len straight to OTP_LogicalRead(), which takes
        any byte address and length."""
        ret, buf = self.floader_handler.otp_read_logical_map(address, 1)
        if ret != ErrType.OK:
            self.logger.error(f"Fail to read eFuse: {ret}")
            return ret, None
        if len(buf) != 1:
            self.logger.error(f"Fail to read eFuse[{hex(address)}]: got {len(buf)} bytes, expect 1")
            return ErrType.SYS_PROTO, None

        return ret, buf[0]

    def set_spic_address_mode(self, mode):
        ret = ErrType.OK
        is_amebad = self.profile_info.is_amebad()
        otp_spic_addr_mode_addr = OtpSpicAddrModeAddrForAmebaD if is_amebad else OtpSpicAddrModeAddr
        otp_spic_addr_mode_mask = OtpSpicAddrModeMaskForAmebaD if is_amebad else OtpSpicAddrModeMask
        otp_spic_addr_mode_pos = OtpSpicAddrModePosForAmebaD if is_amebad else OtpSpicAddrModePos
        otp_spic_addr_mode_4byte = OtpSpicAddrMode4ByteForAmebaD if is_amebad else OtpSpicAddrMode4Byte

        if self.device_info.is_boot_from_nand():
            return ret

        ret, cfg = self.read_logical_otp_byte(otp_spic_addr_mode_addr)
        if ret != ErrType.OK:
            return ret

        if cfg != 0xFF:
            if ((cfg & otp_spic_addr_mode_mask) >> otp_spic_addr_mode_pos) == mode:
                self.logger.info(f"No need to change supported flash size")
                return ErrType.OK

            cfg &= (~otp_spic_addr_mode_mask)
            cfg |= ((mode << otp_spic_addr_mode_pos) & otp_spic_addr_mode_mask)
        else:
            if mode == SpicAddrMode.FOUR_BYTE_MODE.value:
                cfg = otp_spic_addr_mode_4byte
            else:
                self.logger.info(f"No need to change default supported flash size")
                return ErrType.OK

        self.logger.info(f"Program eFuse to change supported flash size {'>' if (mode == SpicAddrMode.FOUR_BYTE_MODE.value) else '<='}16MB")

        # Write only the target byte: OTP_LogicalWrite() programs just the bytes
        # that change, so one byte costs one 4B Type1 entry of physical OTP
        ret = self.floader_handler.otp_write_logical_map(otp_spic_addr_mode_addr, 1, bytes([cfg & 0xFF]))
        if ret != ErrType.OK:
            self.logger.error(f"Fail to program eFuse[{otp_spic_addr_mode_addr}]: {ret}")
            return ret

        ret, cfg = self.read_logical_otp_byte(otp_spic_addr_mode_addr)
        if ret != ErrType.OK:
            return ret

        if ((cfg & otp_spic_addr_mode_mask) >> otp_spic_addr_mode_pos) == mode:
            self.logger.info(f"Program eFuse done")
            return ErrType.OK
        else:
            self.logger.error(f"Fail to verify eFuse[{otp_spic_addr_mode_addr}]")
            self.logger.error(f"Fail to program eFuse")
            return ErrType.SYS_CHECKSUM

    def get_spic_address_mode(self):
        ret = ErrType.OK
        is_amebad = self.profile_info.is_amebad()
        otp_spic_addr_mode_addr = OtpSpicAddrModeAddrForAmebaD if is_amebad else OtpSpicAddrModeAddr
        otp_spic_addr_mode_mask = OtpSpicAddrModeMaskForAmebaD if is_amebad else OtpSpicAddrModeMask
        otp_spic_addr_mode_4byte = OtpSpicAddrMode4ByteForAmebaD if is_amebad else OtpSpicAddrMode4Byte
        mode = SpicAddrMode.THREE_BYTE_MODE.value

        if self.device_info.is_boot_from_nand():
            return ret, mode

        if self.spic_addr_mode_otp_cfg is not None:
            # AutoFlashTypeDetect: set_boot_flash_type() in prepare() already read and
            # verified this byte, no need to read it again. Use it once, as it gets stale
            # if the byte is programmed afterwards.
            cfg = self.spic_addr_mode_otp_cfg
            self.spic_addr_mode_otp_cfg = None
        else:
            ret, cfg = self.read_logical_otp_byte(otp_spic_addr_mode_addr)
            if ret != ErrType.OK:
                return ret, mode

        if cfg != 0xFF:
            if (cfg & otp_spic_addr_mode_mask) == otp_spic_addr_mode_4byte:
                mode = SpicAddrMode.FOUR_BYTE_MODE.value
                self.logger.info(f"Current supported flash size >16MB")
            else:
                self.logger.info(f"Current supported flash size <=16MB")
        else:
            self.logger.info(f"Current supported flash size <=16MB as default")

        return ret, mode

    @staticmethod
    def is_auto_flash_type_detect_supported(profile_info):
        """Only ICs with a boot flash type OTP config (boot_flash_type_config.py) support
        AutoFlashTypeDetect; on other ICs the setting is ignored."""
        return get_boot_flash_type_otp_config(profile_info.device_id) is not None

    # Plausible NOR JEDEC capacity code: log2(bytes) from 64KB up to the Micron/ISSI codes
    # 0x20..0x22 (512Mb..2Gb), mirrors flash_dev_check_valid() in the flashloader
    NOR_CAPACITY_EXP_MIN = 0x10
    NOR_CAPACITY_EXP_MAX = 0x22

    @staticmethod
    def _memory_type_name(memory_type):
        return "NAND" if memory_type == MemoryInfo.MEMORY_TYPE_NAND else "NOR"

    def check_flash_info(self, device_info):
        """Check whether the flash info returned by QUERY is complete and plausible for
        its memory type. Return (ok, reason)."""
        mid = device_info.flash_mid if device_info.flash_mid is not None else 0
        did = (device_info.flash_did or 0) & 0xFF
        # A failed flash init is reported with all-zero flash info, i.e. ID 0x0000
        if (mid, did) in ((0x00, 0x00), (0xFF, 0xFF)):
            return False, f"no flash answers (ID 0x{mid:02X}{did:02X})"

        if device_info.is_boot_from_nand():
            if (device_info.flash_page_size not in (2048, 4096)) or (device_info.flash_pages_per_block == 0) or \
                    (device_info.flash_blocks_per_lun == 0) or (device_info.flash_capacity == 0):
                return False, (f"invalid NAND geometry: page {device_info.flash_page_size}B, "
                               f"{device_info.flash_pages_per_block} pages/block, "
                               f"{device_info.flash_blocks_per_lun} blocks/lun")
        else:
            capacity_exp = ((device_info.flash_did or 0) >> 8) & 0xFF
            if mid in (0x00, 0xFF):
                # A SPI NAND answers the NOR RDID only after a dummy byte: MID is the undriven bus
                return False, f"invalid NOR MID 0x{mid:02X} (ID 0x{mid:02X}{did:02X}{capacity_exp:02X})"
            if not (self.NOR_CAPACITY_EXP_MIN <= capacity_exp <= self.NOR_CAPACITY_EXP_MAX):
                return False, f"invalid NOR capacity code 0x{capacity_exp:02X} (ID 0x{mid:02X}{did:02X}{capacity_exp:02X})"

        return True, ""

    def analyze_flash_info_fail(self, reason):
        """Tell apart a wrong flash type from a flash interface problem."""
        self.logger.warning(f"Flash info invalid: {reason}")
        self.logger.warning(f"Possible causes: the boot select (OTP/trap pin) selects the wrong flash type, "
                            f"or the flash interface is abnormal (pinmux, soldering, power, SPI signal)")

    def auto_detect_flash_type(self):
        """AutoFlashTypeDetect: when the first QUERY does not return valid flash info,
        ask the flashloader to re-initialize SPIC with the other flash type and QUERY
        again. Sets self.flash_type_switched once the flash type is confirmed, so that its
        boot select is programmed even if the first QUERY was already valid."""
        self.flash_type_switched = False
        # Disabled, not a download / erase session, or an IC without a boot select OTP config:
        # never send CONFIG / a second QUERY
        if not (self.auto_flash_type_detect_enabled and self.is_auto_flash_type_detect_supported(self.profile_info)):
            return ErrType.OK

        ok, reason = self.check_flash_info(self.device_info)
        if ok:
            self.logger.info(f"Flash type {self._memory_type_name(self.device_info.memory_type)} detected, "
                             f"no need to switch")
            return self._confirm_flash_type(self.device_info)

        self.analyze_flash_info_fail(reason)
        if not self.device_info.supports_auto_flash_type_detect():
            self.logger.error(f"Flashloader CmdSetVersion {(self.device_info.cmd_set_version >> 8) & 0xFF}."
                              f"{self.device_info.cmd_set_version & 0xFF} does not support auto detect flash type, "
                              f"need >= 2.2")
            return ErrType.SYS_PROTO

        self.logger.info("Auto detect flash type...")
        program_param1 = self.setting.program_config1.to_bytes(8, byteorder="little")
        program_param2 = self.setting.program_config2.to_bytes(8, byteorder="little")
        ret = self.floader_handler.config([program_param1, program_param2], auto_detect_flash_type=True)
        if ret != ErrType.OK:
            self.logger.error(f"Auto detect flash type request fail: {ret}")
            return ret

        # The flashloader re-probes the flash after the CONFIG ACK; a missing NAND costs
        # up to its busy timeout before SENSE is answered
        ret, _ = self.floader_handler.sense(AUTO_DETECT_FLASH_TYPE_TIMEOUT_IN_SECONDS)
        if ret != ErrType.OK:
            self.logger.error(f"Auto detect flash type fail: {ret}")
            return ret

        ret, device_info = self.floader_handler.query()
        if ret != ErrType.OK:
            self.logger.error(f"Query after auto detect flash type fail: {ret}")
            return ret
        self.device_info = device_info

        # The flashloader keeps the other flash type only if it is valid, otherwise it restores
        # the ROM one, which already failed the check above
        ok, reason = self.check_flash_info(device_info)
        if not ok:
            self.logger.error(f"Auto detect flash type fail: no valid flash on either flash type: {reason}")
            self.logger.error("The flash interface may be abnormal (pinmux, soldering, power, SPI signal)")
            return ErrType.SYS_IO

        self.logger.info(f"Auto detect flash type: switched to {self._memory_type_name(device_info.memory_type)}")
        return self._confirm_flash_type(device_info)

    def _confirm_flash_type(self, device_info):
        """Accept the detected flash type for boot select programming, programmed next. The
        device profile does not tell NOR from NAND, the detected flash type is downloaded."""
        if device_info.memory_type not in (MemoryInfo.MEMORY_TYPE_NOR, MemoryInfo.MEMORY_TYPE_NAND):
            self.logger.error(f"Unsupported detected flash type {device_info.memory_type}")
            return ErrType.SYS_PARAMETER

        self.flash_type_switched = True
        return ErrType.OK

    def set_boot_flash_type(self):
        """Program the flash type confirmed by auto detect into the boot select field of
        logical OTP (see boot_flash_type_config.py), so the ROM boots from it instead of
        the trap pin, also when the first QUERY was already valid."""
        self.spic_addr_mode_otp_cfg = None
        if not self.flash_type_switched:
            return ErrType.OK

        # The OTP field layout is per chip: verify the real chip before writing, since the
        # device ID check of show_device_info() only runs after prepare(). Unlike there, an
        # unknown device ID (0xFFFF) blocks the write, as OTP programming is permanent.
        if self.device_info.did != self.profile_info.device_id:
            self.logger.error(f"Device ID mismatch, do not program boot flash type OTP: "
                              f"device {hex(self.device_info.did)}, device profile {hex(self.profile_info.device_id)}")
            return ErrType.SYS_PARAMETER

        otp_cfg = get_boot_flash_type_otp_config(self.device_info.did)
        if otp_cfg is None:
            self.logger.error(f"No boot flash type OTP config for {hex(self.device_info.did)}")
            return ErrType.SYS_PARAMETER

        flash_type = self.device_info.memory_type
        if flash_type not in otp_cfg.values:
            self.logger.error(f"Unsupported detected flash type {flash_type} for boot flash type OTP")
            return ErrType.SYS_PARAMETER

        flash_type_name = self._memory_type_name(flash_type)
        value = otp_cfg.values[flash_type]

        ret, cfg = self.read_logical_otp_byte(otp_cfg.address)
        if ret != ErrType.OK:
            return ret
        # The byte also holds the SPIC address mode: check_supported_flash_size() reuses it
        shares_addr_mode = (otp_cfg.address == OtpSpicAddrModeAddr)
        if shares_addr_mode:
            self.spic_addr_mode_otp_cfg = cfg

        # Unprogrammed byte: like set_spic_address_mode(), the other fields of the
        # byte take their default value 0
        unprogrammed = (cfg == 0xFF)
        base_cfg = 0x00 if unprogrammed else cfg
        cfg = (base_cfg & ~otp_cfg.mask & 0xFF) | (value << otp_cfg.pos)

        # The SPIC address mode shares this byte: program it in the same write, so that
        # check_supported_flash_size() does not need a second write. Only the auto program
        # case; with AutoProgramSpicAddrMode4Byte off, a mismatch is still reported there.
        addr_mode_mask = 0
        if (flash_type == MemoryInfo.MEMORY_TYPE_NOR) and shares_addr_mode and \
                (self.setting.auto_program_spic_addr_mode_4byte != 0):
            addr_mode_mask = OtpSpicAddrModeMask
            four_byte = (self.device_info.flash_capacity // 1024 // 1024) > 16
            cfg = (cfg & ~addr_mode_mask & 0xFF) | (OtpSpicAddrMode4Byte if four_byte else OtpSpicAddrMode3Byte)

        if (not unprogrammed) and (cfg == base_cfg):
            self.logger.info(f"No need to change boot flash type, already boot from {flash_type_name}")
            return ErrType.OK

        # A changed address mode only takes effect after a reset
        self.addr_mode_programmed = (cfg & addr_mode_mask) != (base_cfg & addr_mode_mask)
        self.logger.info(f"Program eFuse[{hex(otp_cfg.address)}] = {hex(cfg)} to boot from {flash_type_name}"
                         f"{' and set the SPIC address mode' if self.addr_mode_programmed else ''}")

        expected = cfg
        ret = self.floader_handler.otp_write_logical_map(otp_cfg.address, 1, bytes([cfg]))
        if ret != ErrType.OK:
            self.logger.error(f"Fail to program eFuse[{hex(otp_cfg.address)}]: {ret}")
            return ret

        self.spic_addr_mode_otp_cfg = None
        ret, cfg = self.read_logical_otp_byte(otp_cfg.address)
        if ret != ErrType.OK:
            return ret

        verify_mask = otp_cfg.mask | addr_mode_mask
        if (cfg & verify_mask) == (expected & verify_mask):
            if shares_addr_mode:
                self.spic_addr_mode_otp_cfg = cfg
            self.logger.info(f"Program eFuse done")
            return ErrType.OK
        else:
            self.logger.error(f"Fail to verify eFuse[{hex(otp_cfg.address)}]: {hex(cfg)}, expect {hex(expected)}")
            self.logger.error(f"Fail to program eFuse")
            return ErrType.SYS_CHECKSUM

    def check_supported_flash_size(self):
        ret = ErrType.OK
        reset_system = False

        self.logger.info(f"Check supported flash size...")
        ret = self.prepare(show_device_info=False)
        if ret != ErrType.OK:
            self.logger.error("Prepare for check supported flash size fail")
            return ret, reset_system

        # The SPIC address mode only applies to NOR, the flash type reported by the device
        if self.device_info.is_boot_from_nand():
            self.logger.info(f"NAND flash, no need to check the SPIC address mode")
            return ret, reset_system

        ret, mode = self.get_spic_address_mode()
        if ret != ErrType.OK:
            return ret, reset_system

        flash_size = self.device_info.flash_capacity // 1024 // 1024  # MB
        # The address mode was programmed together with the boot select in prepare():
        # it is already right, but only takes effect after a reset
        if self.addr_mode_programmed:
            reset_system = True
        if self.setting.auto_program_spic_addr_mode_4byte == 0:
            if (mode == SpicAddrMode.THREE_BYTE_MODE.value) and (flash_size > 16):
                self.logger.warning(f"Flash size: {flash_size}MB, OTP supported flash size <= 16MB")
                ret = ErrType.SYS_CANCEL
            if (mode == SpicAddrMode.FOUR_BYTE_MODE.value) and (flash_size <= 16):
                self.logger.warning(f"Flash size: {flash_size}MB, OTP supported flash size >16MB")
                ret = ErrType.SYS_CANCEL
        else:
            if mode == SpicAddrMode.THREE_BYTE_MODE.value and flash_size > 16:
                self.logger.warning(f"OTP supports flash size <=16MB, tool will program OTP to support flash size >16MB")
                ret = self.set_spic_address_mode(SpicAddrMode.FOUR_BYTE_MODE.value)
                reset_system = True
            elif mode == SpicAddrMode.FOUR_BYTE_MODE.value and flash_size <= 16:
                self.logger.warning(f"OTP supports flash size >16MB, tool will program OTP to support flash size <=16MB")
                ret = self.set_spic_address_mode(SpicAddrMode.THREE_BYTE_MODE.value)
                reset_system = True

            if reset_system:
                boot_delay = self.setting.usb_rom_boot_delay_in_second if self.use_usb_boot_delay() else self.setting.rom_boot_delay_in_second
                # reset floader with next option
                self.floader_handler.next_operation(NextOpType.REBURN, 0)
                self.logger.info(f"Reburn delay {boot_delay}s")
                time.sleep(boot_delay)

        return ret, reset_system

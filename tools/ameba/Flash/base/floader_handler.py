#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0

import time
import ctypes
from collections import deque

from .sense_status import *
from .device_info import *
from .next_op import *
from .flash_utils import *
from .rtk_utils import RtkUtils


BAUDSET = 0x81
QUERY = 0x02

# SENSE poll period while waiting for the floader boot, see FloaderHandler.wait_boot()
FLOADER_BOOT_POLL_INTERVAL_IN_SECONDS = 0.005
CONFIG = 0x83
WRITE = 0x84
READ = 0x05
CHKSM = 0x06
SENSE = 0x07
# SENSE response payload: SENSE, opcode, status, data (4B), as SENSE_RESPONSE_PAYLOAD_LEN of floader
SENSE_RESPONSE_PAYLOAD_LEN = 7
NEXTOP = 0x08
# SHA-256 of flash/RAM data, since CmdSetVersion 2.3
HASH = 0x09
HASH_DIGEST_SIZE = 32

FS_ERASE = 0xA0
FS_RDSTS = 0x21
FS_WTSTS = 0xA2
FS_MKBAD = 0xA3
FS_CHKMAP = 0x24
FS_CHKBAD = 0x25
FS_CHKBLK = 0x26

OTP_RRAW = 0x40
OTP_WRAW = 0xC1
OTP_RMAP = 0x42
OTP_WMAP = 0xC3
KEY_PROG = 0xC4

MEM_TYPE_META = 0x7F
WRITE_TYPE_ENCRYPTED_BIT = 0x80
WRITE_TYPE_MEM_MASK = 0x7F

META_ENC_MODE_NONE = 0x00
META_ENC_MODE_CTR = 0x01
META_ENC_MODE_XTS = 0x02
META_ENC_MODE_GCM = 0x03

ACK_BUF_EMPTY = 0xB0
ACK_BUF_FULL = 0xB1

NP_EXIT = 0x01
NP_BAUDRATE_RECOVER = 0x02

SOF = 0xA5

QUERY_DATA_OFFSET_DID = 0
QUERY_DATA_OFFSET_IMAGE_TYPE = 2
QUERY_DATA_OFFSET_CMD_SET_VERSION = 4
QUERY_DATA_OFFSET_MEMORY_TYPE = 6
QUERY_DATA_OFFSET_FLASH_MID = 7
QUERY_DATA_OFFSET_FLASH_DID = 8
QUERY_DATA_OFFSET_FLASH_MFG = 10
QUERY_DATA_OFFSET_FLASH_MODEL = 22
QUERY_DATA_OFFSET_FLASH_PAGE_SIZE = 42
QUERY_DATA_OFFSET_FLASH_OOB_SIZE = 46
QUERY_DATA_OFFSET_FLASH_PAGES_PER_BLOCK = 48
QUERY_DATA_OFFSET_FLASH_BLOCKS_PER_LUN = 52
QUERY_DATA_OFFSET_FLASH_LUNS_PER_TARGET = 56
QUERY_DATA_OFFSET_FLASH_MAX_BAD_BLOCKS_PER_LUN = 57
QUERY_DATA_OFFSET_FLASH_REQ_HOST_ECC_LEVEL = 59
QUERY_DATA_OFFSET_FLASH_TARGETS = 60
QUERY_DATA_OFFSET_FLASH_CAPACITY = 61
QUERY_DATA_OFFSET_WIFI_MAC = 71
QUERY_DATA_OFFSET_UUID = 77
# QUERY response data length, without the opcode byte
QUERY_RESPONSE_DATA_LEN = 128
# CONFIG config[2] bit0: request the flashloader to re-initialize SPIC with the other
# flash type (NOR <-> NAND), checked by the flash info of the next QUERY. Since CmdSetVersion 2.2
CONFIG_AUTO_DETECT_FLASH_TYPE_EN = 0x01
# CONFIG config[0] bit4: memset the range of FS_ERASE RAM, with the value of byte2 (config[0] bits 23~16).
# Otherwise FS_ERASE RAM does nothing
CONFIG_RAM_MEMSET_EN = 0x10
CONFIG_RAM_MEMSET_VALUE_SHIFT = 16
CONFIG_RAM_MEMSET_VALUE_MASK = 0xFF

# Read otp logical map time:26ms, physical map time: 170ms
# Program otp logical map time: 7ms
OTP_READ_TIMEOUT_IN_SECONDS = 10
# Delay between an OTP write request and its SENSE
OTP_WRITE_DELAY_IN_SECONDS = 0.05

# WRITE frames queued on AmebaRemoteService ahead of the floader ACK. The server still writes one frame at a time,
# right after the ACK of the one before, so the depth only has to cover the client round trip (~1-5ms) per frame
REMOTE_WRITE_QUEUE_DEPTH = 4


class FloaderHandler(object):
    def __init__(self, ameba_obj):
        self.ameba = ameba_obj
        self.serial_port = ameba_obj.serial_port
        self.profile = ameba_obj.profile_info
        self.logger = ameba_obj.logger
        self.setting = ameba_obj.setting
        # WRITE frames queued on AmebaRemoteService, not yet acknowledged: (request, length, timeout, full_timeout)
        self._queued = deque()
        super().__init__()

    # Error codes the device returns for the request itself (bad command, parameter or data),
    # a resend of the same frame fails the same way
    _NO_RETRY_ERRORS = (ErrType.DEV_INVALID, ErrType.DEV_ADDRESS, ErrType.DEV_HARDWARE,
                        ErrType.DEV_NAND_BIT_FLIP_FATAL)

    @staticmethod
    def _device_error(code):
        # Map a device error byte to ErrType so that callers can compare it, keep the raw int if unknown
        try:
            return ErrType(code)
        except ValueError:
            return code

    @staticmethod
    def _build_frame(request, length):
        len_l = length & 0xFF
        len_h = (length >> 8) & 0xFF

        frame_bytes = bytearray([SOF, len_l, len_h, (len_l ^ len_h) & 0xFF])
        frame_bytes += request[:length]
        frame_bytes += (sum(request) & 0xFF).to_bytes(1, byteorder="little")
        return frame_bytes

    def _use_write_queue(self):
        return getattr(self.ameba.serial_port, "supports_write_queue", False)

    def _queue_write(self, request, length, timeout, full_timeout):
        """Queue a WRITE frame on AmebaRemoteService without waiting for its ACK, see RemoteSerial.queue_write()"""
        if self.ameba.is_cancelled():
            return ErrType.SYS_CANCEL
        port = self.ameba.serial_port
        try:
            if not self._queued:
                port.flushInput()
            port.queue_write(self._build_frame(request, length))
        except Exception as err:
            self.logger.debug(f"Queue write exception: {err}")
            return ErrType.SYS_CANCEL if self.ameba.is_cancelled() else ErrType.SYS_IO
        self._queued.append((request, length, timeout, full_timeout))
        if len(self._queued) >= REMOTE_WRITE_QUEUE_DEPTH:
            return self._wait_queued(len(self._queued) - REMOTE_WRITE_QUEUE_DEPTH + 1)
        return ErrType.OK

    def _wait_queued(self, count=None):
        """Wait the ACK of the oldest count queued frames (all by default). On any other response (or none), the
        server dropped the frames queued after: reset its queue and resend them from the first one without ACK
        with send_request(), which handles ACK_BUF_FULL, ERR_FULL and the retries as before."""
        port = self.ameba.serial_port
        count = len(self._queued) if count is None else count
        while count > 0 and self._queued:
            timeout = self._queued[0][2]
            deadline = time.monotonic() + timeout
            byte = None
            try:
                while not self.ameba.is_cancelled():
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        break
                    byte, stopped = port.queue_read_response(min(remaining, 0.1))
                    if (byte is not None) or stopped:
                        break
            except Exception as err:
                self.logger.debug(f"Queue response exception: {err}")
                self._queued.clear()
                return ErrType.SYS_CANCEL if self.ameba.is_cancelled() else ErrType.SYS_IO
            if self.ameba.is_cancelled():
                self._queued.clear()
                return ErrType.SYS_CANCEL
            if byte == ACK_BUF_EMPTY:
                self._queued.popleft()
                count -= 1
                continue

            resend = list(self._queued)
            self._queued.clear()
            try:
                port.queue_reset()
            except Exception as err:
                self.logger.debug(f"Queue reset exception: {err}")
                return ErrType.SYS_IO
            if byte == ACK_BUF_FULL:
                # Frame accepted, but it took the last free slot: let the floader drain first
                self.logger.debug(f"Queued frame ACK: Rx buffer full (frame accepted), resend {len(resend) - 1} frames")
                resend = resend[1:]
                time.sleep(self.setting.request_retry_interval_second)
            else:
                self.logger.debug(f"Queued frame response {'timeout' if byte is None else hex(byte)}, resend {len(resend)} frames")
            for request, length, timeout, full_timeout in resend:
                ret, _ = self.send_request(request, length, timeout, is_sync=False, full_timeout=full_timeout)
                if ret != ErrType.OK:
                    return ret
            return ErrType.OK
        return ErrType.OK

    def send_request(self, request, length, timeout, is_sync=True, full_timeout=None):
        ret = ErrType.SYS_UNKNOWN
        response_bytes = None
        if self._queued:
            # A request goes on only once all frames queued before are acknowledged
            ret = self._wait_queued()
            if ret != ErrType.OK:
                return ret, response_bytes
        # A frame rejected with ERR_FULL (frame buffer full) was not queued by the floader, so it is resent
        # until the floader drains a slot (it may be erasing a block for seconds), without using up the retries
        full_deadline = time.monotonic() + (timeout if full_timeout is None else full_timeout)

        frame_bytes = self._build_frame(request, length)

        try:
            retry = 0
            while retry < self.setting.request_retry_count:
                if self.ameba.is_cancelled():
                    return ErrType.SYS_CANCEL, response_bytes
                retry += 1

                self.serial_port.flushInput()
                self.serial_port.flushOutput()

                self.ameba.write_bytes(frame_bytes)
                self.logger.debug(f"Request: len={length}, payload={request.hex()}")

                ret, ret_byte = self.ameba.read_bytes(timeout)
                if ret != ErrType.OK:
                    self.logger.debug(f"Response error: {ret}, timeout:{timeout}")
                    continue
                if is_sync:
                    if ret_byte[0] == SOF:
                        ret, ret_bytes = self.ameba.read_bytes(timeout, size=3)
                        if ret == ErrType.OK:
                            len_l = ret_bytes[0]
                            len_h = ret_bytes[1]
                            len_xor = ret_bytes[2]
                            response_len = (len_h << 8) + len_l
                            if len_xor == (len_l ^ len_h):
                                ret, response_bytes = self.ameba.read_bytes(self.setting.async_response_timeout_in_second,
                                                                            size=response_len + 1)
                                if ret == ErrType.OK:
                                    if response_len >= len(response_bytes) - 1:
                                        self.logger.debug(
                                            f"Response: len={response_len}, payload={response_bytes.hex()}")
                                        checksm = sum(response_bytes[:response_len]) % 256
                                        if checksm == response_bytes[response_len]:
                                            self.logger.debug(f"Checksum={checksm}({hex(checksm)}), ok")
                                            break
                                        else:
                                            self.logger.debug(
                                                f"Response checksum error: expect {hex(checksm)}, get {hex(response_bytes[response_len])}")
                                            ret = ErrType.SYS_CHECKSUM
                                    else:
                                        ret = ErrType.SYS_PROTO
                                        self.logger.debug(
                                            f"Response length error:  expect {len_xor}, get {len_l ^ len_h}")
                                else:
                                    self.logger.debug(f"Read response payload error: {ret}")
                            else:
                                ret = ErrType.SYS_PROTO
                                self.logger.debug(f"Response length check error:  {ret_bytes.hex()}")
                        else:
                            ret = ErrType.SYS_PROTO
                            self.logger.error(f"Read response length error: {ret}")
                    elif ret_byte[0] >= ErrType.DEV_ERR_BASE.value:
                        ret = self._device_error(ret_byte[0])
                        self.logger.debug(f"Negative response 0x{ret_byte.hex()}: {ret}")
                        if ret_byte[0] == ErrType.DEV_FULL.value:
                            ret = ErrType.DEV_FULL
                            if time.monotonic() < full_deadline:
                                retry -= 1
                    else:
                        ret = ErrType.SYS_PROTO
                        self.logger.debug(f"Unexpected response opcode {ret_byte.hex()}")
                else:
                    if ret_byte[0] == ACK_BUF_FULL:
                        # Frame accepted, but it took the last free slot: let the floader drain first
                        self.logger.debug(f"ACK: Rx buffer full (frame accepted)")
                        ret = ErrType.OK
                        time.sleep(self.setting.request_retry_interval_second)
                    elif ret_byte[0] == ErrType.DEV_FULL.value:
                        # Frame NOT accepted (frame buffer full, or UART FIFO overflow): resend the same frame
                        self.logger.debug(f"ERR_FULL (0xE4): frame rejected, retrying")
                        ret = ErrType.DEV_FULL
                        if time.monotonic() < full_deadline:
                            retry -= 1
                    elif ret_byte[0] == ACK_BUF_EMPTY:
                        self.logger.debug(f"Response: ACK")
                        ret = ErrType.OK
                        break
                    elif ret_byte[0] >= ErrType.DEV_ERR_BASE.value:
                        ret = self._device_error(ret_byte[0])
                        self.logger.debug(f"Negative response 0x{ret_byte.hex()}: {ret}")
                        if ret_byte[0] in (ErrType.DEV_FULL.value, ErrType.DEV_BUSY.value):
                            time.sleep(self.setting.request_retry_interval_second)
                    else:
                        ret = ErrType.SYS_PROTO
                        self.logger.debug(f"Unexpected response {ret_byte}")

                if ret == ErrType.OK or ret == ErrType.SYS_CANCEL or ret in self._NO_RETRY_ERRORS:
                    break
                else:
                    time.sleep(self.setting.request_retry_interval_second)
        except Exception as err:
            self.logger.debug(f"Response exception: {err}")
            ret = ErrType.SYS_CANCEL if self.ameba.is_cancelled() else ErrType.SYS_IO
        return ret, response_bytes

    def sense(self, timeout, op_code=None, data=None):
        self.logger.debug(f"Sense...")
        for retry in range(self.setting.request_retry_count):
            ret, sense_ack = self.send_request(SENSE.to_bytes(1, byteorder="little"), length=1, timeout=timeout)
            if ret != ErrType.OK or sense_ack[0] == SENSE:
                break
            # Not the SENSE response, e.g. a late reply to an earlier retried request.
            # SENSE only reads the execute status of the last command, so ask again:
            # send_request() flushes the input before resending
            ret = ErrType.SYS_PROTO
            self.logger.debug(f"Sense retry {retry + 1}#: unexpected opcode {sense_ack[0]}")

        if ret == ErrType.OK:
            sense_status = SenseStatus()
            self.logger.debug(f"Sense response raw data: {sense_ack.hex()}")
            ret = sense_status.parse(sense_ack, 1)
            if ret == ErrType.OK:
                self.logger.debug(
                    f"Sense response: opcode={hex(sense_status.op_code)}, status=0x{format(sense_status.status, '02x')}, data={hex(sense_status.data)}")
                if sense_status.status != ErrType.OK.value:
                    # Map the raw device status to ErrType so callers can compare against
                    # members (e.g. DEV_NAND_BAD_BLOCK); keep the raw int for unknown codes
                    try:
                        ret = ErrType(sense_status.status)
                    except ValueError:
                        ret = sense_status.status
                    self.logger.debug(
                        f"Sense fail: opcode={hex(sense_status.op_code)}, data={hex(sense_status.data)}, status={ret}")
                elif (op_code is not None) and (sense_status.op_code != op_code):
                    ret = ErrType.SYS_PROTO
                    self.logger.error(
                        f"Sense protocol error: expect opcode-data {hex(op_code)}-{data if data is None else hex(data)}, get {hex(sense_status.op_code)}-{hex(sense_status.data)}")
                elif (data is not None) and sense_status.data != data:
                    # Silent-loss guard: when a WRITE frame is dropped (e.g. UART FIFO
                    # overflow on the device), floader's last-processed addr lags
                    # behind what the host sent. Without this check, downloads finish
                    # "successfully" but flash is missing pages → CHKSM fails later.
                    ret = ErrType.SYS_PROTO
                    self.logger.error(
                        f"Sense data mismatch: opcode={hex(sense_status.op_code)} expect data={hex(data)}, get {hex(sense_status.data)} — frame loss")
                else:
                    self.logger.debug("Sense ok")
            else:
                self.logger.debug(f"Sense fail to parse sense response")
        else:
            self.logger.debug(f"Sense fail: {ret}")
        return ret, sense_ack

    def _rx_waiting(self):
        # serial.Serial / UsbCdcSerial: in_waiting, RemoteSerial: inWaiting()
        port = self.serial_port
        return port.in_waiting if hasattr(port, "in_waiting") else port.inWaiting()

    @staticmethod
    def _find_sense_ok(data):
        """True if data holds a whole SENSE response frame (SOF lenL lenH lenL^lenH, payload
        SENSE op status data[4], checksum) with a valid checksum and status OK"""
        plen = SENSE_RESPONSE_PAYLOAD_LEN
        head = bytes([SOF, plen & 0xFF, (plen >> 8) & 0xFF, (plen & 0xFF) ^ ((plen >> 8) & 0xFF), SENSE])
        pos = data.find(head)
        while pos >= 0:
            end = pos + 4 + plen
            if end >= len(data):
                return False
            payload = data[pos + 4:end]
            if (sum(payload) & 0xFF) == data[end] and payload[2] == ErrType.OK.value:
                return True
            pos = data.find(head, pos + 1)
        return False

    def wait_boot(self, timeout):
        """Poll SENSE every FLOADER_BOOT_POLL_INTERVAL_IN_SECONDS until the floader answers,
        instead of a fixed boot delay. Not with send_request(): its read timeout (the serial port
        timeout) and retry sleep would make each poll 10-20ms.
        A SENSE sent before the floader UART init is dropped (the init clears the RX FIFO). The
        floader is up on its first byte that the ROM and the ASCII boot log never send: SOF, or an
        error code such as ERR_FULL for the RX FIFO overrun caused by the earlier SENSE polls.
        Returns (ret, handshaked): handshaked when a whole SENSE response with a valid checksum
        and status OK was received, which is the floader handshake itself, so that the caller
        skips another SENSE; otherwise the caller confirms the floader with handshake()."""
        frame = bytes([SOF, 1, 0, 1, SENSE, SENSE])
        start = time.monotonic()
        while True:
            # Before the floader is up only ROM bytes and boot log come: drop them
            self.serial_port.flushInput()
            self.ameba.write_bytes(frame)
            rx = b""
            up_at = None
            poll_end = time.monotonic() + FLOADER_BOOT_POLL_INTERVAL_IN_SECONDS
            while time.monotonic() < poll_end:
                if self.ameba.is_cancelled():
                    return ErrType.SYS_CANCEL, False
                n = self._rx_waiting()
                if n <= 0:
                    # Not past the window: sleep(0.001) lasts ~1.6ms on Windows
                    time.sleep(max(0.0, min(0.001, poll_end - time.monotonic())))
                    continue
                rx += self.serial_port.read(n)
                if self._find_sense_ok(rx):
                    self.logger.debug(f"Floader up and SENSE ok after {int((time.monotonic() - start) * 1000)}ms")
                    return ErrType.OK, True
                if (up_at is None) and any((b == SOF) or (b >= ErrType.DEV_ERR_BASE.value) for b in rx):
                    # Up: no more SENSE is sent, so that no extra response is left for the next
                    # request; wait one more window for the rest of this response
                    up_at = time.monotonic()
                    poll_end = up_at + FLOADER_BOOT_POLL_INTERVAL_IN_SECONDS
            if up_at is not None:
                # Up, but no whole SENSE response with status OK (e.g. ERR_FULL of an overrun):
                # the caller handshakes, send_request() drops what is left before its SENSE
                self.logger.debug(f"Floader up after {int((up_at - start) * 1000)}ms, no SENSE ok: {rx.hex()}")
                return ErrType.OK, False
            if time.monotonic() - start >= timeout:
                self.logger.debug(f"Floader not up in {int(timeout * 1000)}ms")
                return ErrType.DEV_TIMEOUT, False

    def handshake(self, baudrate):
        ret = ErrType.SYS_UNKNOWN

        self.logger.debug(f"Floader handshake start")
        try:
            if self.serial_port.baudrate != baudrate and self.setting.switch_baudrate_at_floader == 1:
                baudset = [BAUDSET]

                baudset.extend(list(baudrate.to_bytes(4, byteorder="little")))

                self.logger.debug(f"BAUDSET {baudrate}")

                baudset_bytes = bytearray(baudset)
                ret, _ = self.send_request(baudset_bytes, len(baudset_bytes), self.setting.async_response_timeout_in_second,
                                           is_sync=False)
                if ret != ErrType.OK:
                    self.logger.debug(f"BAUDSET fail: {ret}")
                    return ret
                ret = self.ameba.switch_baudrate(baudrate, self.setting.baudrate_switch_delay_in_second, True)
                if ret != ErrType.OK:
                    self.logger.error(f"Fail to switch baudrate to {baudrate}: {ret}")
                    return ret

            for retry in range(3):
                if retry > 0:
                    self.logger.debug(f"Sense retry {retry}#")
                else:
                    self.logger.debug("Sense")

                ret, resp = self.sense(self.setting.sync_response_timeout_in_second)
                if ret == ErrType.OK:
                    break
                else:
                    self.logger.debug(f"Sense failed: {ret}")
                    time.sleep(self.setting.request_retry_interval_second)
                    continue

            if ret == ErrType.OK:
                self.logger.debug(f"Floader handshake done")
            else:
                self.logger.error(f"Floader handshake timeout")
        except Exception as err:
            self.logger.error(f"Floader handshake exception: {err}")

        return ret

    def query(self):
        device_info = DeviceInfo()
        self.logger.debug(f"QUERY...")
        ret, resp = self.send_request(QUERY.to_bytes(1, byteorder="little"), length=1,
                                      timeout=self.setting.sync_response_timeout_in_second)
        if ret == ErrType.OK:
            if resp[0] == (QUERY) and len(resp) < 1 + QUERY_RESPONSE_DATA_LEN:
                self.logger.debug(f"Query: response too short: {len(resp)}B")
                ret = ErrType.SYS_PROTO
            elif resp[0] == (QUERY):
                device_info.did = resp[QUERY_DATA_OFFSET_DID + 1] + (resp[QUERY_DATA_OFFSET_DID + 2] << 8)
                device_info.image_type = resp[QUERY_DATA_OFFSET_IMAGE_TYPE + 1] + (
                            resp[QUERY_DATA_OFFSET_IMAGE_TYPE + 2] << 8)
                device_info.cmd_set_version = resp[QUERY_DATA_OFFSET_CMD_SET_VERSION + 1] + (
                            resp[QUERY_DATA_OFFSET_CMD_SET_VERSION + 2] << 8)
                device_info.wifi_mac = resp[QUERY_DATA_OFFSET_WIFI_MAC + 1: QUERY_DATA_OFFSET_WIFI_MAC + 1 + 6]
                device_info.uuid = (resp[QUERY_DATA_OFFSET_UUID + 1]
                                    + (resp[QUERY_DATA_OFFSET_UUID + 2] << 8)
                                    + (resp[QUERY_DATA_OFFSET_UUID + 3] << 16)
                                    + (resp[QUERY_DATA_OFFSET_UUID + 4] << 24))
                device_info.memory_type = resp[QUERY_DATA_OFFSET_MEMORY_TYPE + 1]
                device_info.flash_mid = resp[QUERY_DATA_OFFSET_FLASH_MID + 1]
                device_info.flash_did = resp[QUERY_DATA_OFFSET_FLASH_DID + 1] + (
                            resp[QUERY_DATA_OFFSET_FLASH_DID + 2] << 8)
                # Copied as is from the NAND ONFI parameter page (all 0 for NOR): only for display, so
                # do not fail on non UTF-8 bytes, and keep them ASCII (e.g. "\xff") for a GBK console
                device_info.flash_mfg = resp[
                                        QUERY_DATA_OFFSET_FLASH_MFG + 1: QUERY_DATA_OFFSET_FLASH_MFG + 1 + 12].decode(
                    "utf-8", errors="backslashreplace").rstrip("\x00 ")
                device_info.flash_model = resp[
                                          QUERY_DATA_OFFSET_FLASH_MODEL + 1: QUERY_DATA_OFFSET_FLASH_MODEL + 1 + 20].decode(
                    "utf-8", errors="backslashreplace").rstrip("\x00 ")
                device_info.flash_page_size = (resp[QUERY_DATA_OFFSET_FLASH_PAGE_SIZE + 1]
                                               + (resp[QUERY_DATA_OFFSET_FLASH_PAGE_SIZE + 2] << 8)
                                               + (resp[QUERY_DATA_OFFSET_FLASH_PAGE_SIZE + 3] << 16)
                                               + (resp[QUERY_DATA_OFFSET_FLASH_PAGE_SIZE + 4] << 24))
                device_info.flash_oob_size = (resp[QUERY_DATA_OFFSET_FLASH_OOB_SIZE + 1] + (
                            resp[QUERY_DATA_OFFSET_FLASH_OOB_SIZE + 2] << 8))
                device_info.flash_pages_per_block = (resp[QUERY_DATA_OFFSET_FLASH_PAGES_PER_BLOCK + 1]
                                                     + (resp[QUERY_DATA_OFFSET_FLASH_PAGES_PER_BLOCK + 2] << 8)
                                                     + (resp[QUERY_DATA_OFFSET_FLASH_PAGES_PER_BLOCK + 3] << 16)
                                                     + (resp[QUERY_DATA_OFFSET_FLASH_PAGES_PER_BLOCK + 4] << 24))
                device_info.flash_blocks_per_lun = (resp[QUERY_DATA_OFFSET_FLASH_BLOCKS_PER_LUN + 1]
                                                    + (resp[QUERY_DATA_OFFSET_FLASH_BLOCKS_PER_LUN + 2] << 8)
                                                    + (resp[QUERY_DATA_OFFSET_FLASH_BLOCKS_PER_LUN + 3] << 16)
                                                    + (resp[QUERY_DATA_OFFSET_FLASH_BLOCKS_PER_LUN + 4] << 24))
                device_info.flash_luns_per_target = resp[QUERY_DATA_OFFSET_FLASH_LUNS_PER_TARGET + 1]
                device_info.flash_max_bad_block_per_lun = (resp[QUERY_DATA_OFFSET_FLASH_MAX_BAD_BLOCKS_PER_LUN + 1]
                                                           + (resp[
                                                                  QUERY_DATA_OFFSET_FLASH_MAX_BAD_BLOCKS_PER_LUN + 2] << 8))
                device_info.flash_req_host_ecc_level = resp[QUERY_DATA_OFFSET_FLASH_REQ_HOST_ECC_LEVEL + 1]
                device_info.flash_targets = resp[QUERY_DATA_OFFSET_FLASH_TARGETS + 1]
                device_info.flash_capacity = (resp[QUERY_DATA_OFFSET_FLASH_CAPACITY + 1]
                                              + (resp[QUERY_DATA_OFFSET_FLASH_CAPACITY + 2] << 8)
                                              + (resp[QUERY_DATA_OFFSET_FLASH_CAPACITY + 3] << 16)
                                              + (resp[QUERY_DATA_OFFSET_FLASH_CAPACITY + 4] << 24))
            else:
                self.logger.debug(f"Query: unexpected response: {resp[0]}")
                ret = ErrType.SYS_PROTO

        return ret, device_info

    def config(self, configs, auto_detect_flash_type=False):
        if auto_detect_flash_type:
            # config[2] is the low word of ProgramConfig2
            word = int.from_bytes(configs[1], byteorder="little") | CONFIG_AUTO_DETECT_FLASH_TYPE_EN
            configs = [configs[0], word.to_bytes(8, byteorder="little")]

        config_data = [(CONFIG)]

        config_data.append(configs[0][0])
        config_data.append(configs[0][1])
        config_data.append(configs[0][2])
        config_data.append(configs[0][3])
        config_data.append(configs[0][4])
        config_data.append(configs[0][5])
        config_data.append(configs[0][6])
        config_data.append(configs[0][7])

        config_data.append(configs[1][0])
        config_data.append(configs[1][1])
        config_data.append(configs[1][2])
        config_data.append(configs[1][3])
        config_data.append(configs[1][4])
        config_data.append(configs[1][5])
        config_data.append(configs[1][6])
        config_data.append(configs[1][7])

        request_bytes = bytearray(config_data)
        self.logger.debug(f"CONFIG: {configs[0].hex()} {configs[1].hex()}")
        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second, is_sync=False)

        return ret

    def next_operation(self, opcode, operand):
        request_data = [NEXTOP]

        request_data.append((opcode.value) & 0xFF)
        request_data.extend(list(operand.to_bytes(4, byteorder="little")))

        self.logger.debug(f"NEXTOTP: opecode={opcode}, operand={operand}")

        request_bytes = bytearray(request_data)

        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.sync_response_timeout_in_second, is_sync=False)

        return ret

    def reset_in_download_mode(self):
        self.logger.debug(f"Reset in download mode")
        return self.next_operation(NextOpType.REBURN, 0)

    def write(self, mem_type, src, size, addr, timeout, need_sense=False, queued=False):
        """queued: with a remote server supporting it, queue the frame without waiting for its ACK, which is then
        checked by a later request. Only for frames that may be written twice (NOR/RAM), as a frame queued
        after a failed one is resent."""
        sense_status = SenseStatus()

        write_data = [WRITE]
        write_data.append(mem_type&0xFF)
        write_data.extend(list(addr.to_bytes(4, byteorder="little")))

        write_array = bytearray(write_data)
        write_array += src[:size]

        self.logger.debug(f"WRITE: addr={hex(addr)}, size={size}, mem_type={mem_type}, need_sense={need_sense}")
        if queued and (not need_sense) and self._use_write_queue():
            return self._queue_write(write_array, len(write_array), self.setting.write_response_timeout_in_second, timeout)
        ret, _ = self.send_request(write_array, len(write_array), self.setting.write_response_timeout_in_second, is_sync=False,
                                   full_timeout=timeout)
        if ret == ErrType.OK:
            if need_sense:
                ret, sense_ack = self.sense(timeout, op_code=WRITE, data=addr)
                if ret != ErrType.OK:
                    self.logger.error(f"WRITE addr={hex(addr)} fail: {ret}")

        return ret

    def write_meta_data(self, enc_mode=META_ENC_MODE_NONE, iv=b"", key_map=b"",
                        rsip_meta=None):
        """Send WRITE Type=0x7F to set encryption meta data before binary download.

        Two calling modes:

        RSIP multi-region (new, preferred):
            rsip_meta = bytes produced by manifest_parser.build_rsip_meta().
            Format: num_regions(1B) + N × (enc_mode + rsip_iv[8] + logical_start[4]).
            Pass rsip_meta=... and leave enc_mode/iv/key_map at defaults.

        Legacy single enc_mode (backward compatible):
            Pass enc_mode + optional iv/key_map.  Used by non-RSIP flows.
        """
        if rsip_meta is not None:
            meta_data = rsip_meta
            # New format: rsip_meta[0]=meta_type, rsip_meta[1]=num_regions
            self.logger.info(
                f"WRITE meta (RSIP): {len(rsip_meta)} bytes, "
                f"meta_type=0x{rsip_meta[0]:02x}, {rsip_meta[1]} region(s)")
        else:
            meta_data = bytes([enc_mode]) + iv + key_map
            self.logger.debug(
                f"WRITE meta: enc_mode={enc_mode}, iv_len={len(iv)}, "
                f"map_len={len(key_map)}")

        request_data = [WRITE]
        request_data.append(MEM_TYPE_META)
        request_data.extend(list((0).to_bytes(4, byteorder="little")))  # addr = 0
        request_data.extend(meta_data)

        request_bytes = bytearray(request_data)
        ret, _ = self.send_request(request_bytes, len(request_bytes),
                                   self.setting.async_response_timeout_in_second, is_sync=False)
        if ret != ErrType.OK:
            self.logger.error(f"WRITE meta request fail: {ret}")
            return ret

        ret, _ = self.sense(self.setting.sync_response_timeout_in_second, op_code=WRITE, data=0)
        if ret != ErrType.OK:
            self.logger.error(f"WRITE meta sense fail: {ret}")
        return ret

    def read(self, mem_type, addr, size, timeout):
        resp = None

        read_data = [READ]
        read_data.append((mem_type & 0xFF))
        read_data.extend(list(addr.to_bytes(4, byteorder="little")))
        read_data.extend(list(size.to_bytes(4, byteorder="little")))

        self.logger.debug(f"READ: addr={hex(addr)}, size={size}, mem_type={mem_type}")
        read_bytes = bytearray(read_data)
        ret, resp_ack = self.send_request(read_bytes, len(read_bytes), timeout)
        if ret == ErrType.OK:
            if resp_ack[0] == READ:
                resp = bytes(resp_ack[1:size + 1])
            else:
                self.logger.debug(f"READ got unexpected response {hex(resp_ack[0])}")
                ret = ErrType.SYS_PROTO
        else:
            self.logger.debug(f"READ fail: {ret}")

        return ret, resp

    def checksum(self, mem_type,  start_addr, end_addr, size, timeout):
        chk_rest = 0
        request_data = [CHKSM]
        request_data.append((mem_type & 0xFF))
        request_data.extend(list(start_addr.to_bytes(4, byteorder='little')))

        request_data.extend(list(end_addr.to_bytes(4, byteorder='little')))

        request_data.extend(list(size.to_bytes(4, byteorder='little')))

        self.logger.debug(f"CHKSM: start={hex(start_addr)}, end={hex(end_addr)}, size={size}, mem_type={mem_type}")
        request_bytes = bytearray(request_data)
        ret, resp = self.send_request(request_bytes, len(request_bytes), timeout)
        if ret == ErrType.OK:
            if resp[0] == int(CHKSM):
                chk_rest = resp[1] + (resp[2] << 8) + (resp[3] << 16) + (resp[4] << 24)
                self.logger.debug(f"CHKSM: result={hex(chk_rest)}")
            else:
                self.logger.debug(f"CHKSM: unexpected response {resp[0]}")
                ret = ErrType.SYS_PROTO
        else:
            self.logger.error(f"CHKSM fail: {ret}")

        return ret, chk_rest

    def hash(self, mem_type, start_addr, end_addr, size, timeout):
        """SHA-256 of size bytes from start_addr, calculated by the flashloader (CmdSetVersion 2.3).
        Same request as CHKSM: NAND skips the bad blocks in [start_addr, end_addr). size need not
        be page aligned. Returns (ret, digest), digest is None on failure."""
        request_data = [HASH, mem_type & 0xFF]
        request_data.extend(list(start_addr.to_bytes(4, byteorder='little')))
        request_data.extend(list(end_addr.to_bytes(4, byteorder='little')))
        request_data.extend(list(size.to_bytes(4, byteorder='little')))

        self.logger.debug(f"HASH: start={hex(start_addr)}, end={hex(end_addr)}, size={size}, mem_type={mem_type}")
        request_bytes = bytearray(request_data)
        ret, resp = self.send_request(request_bytes, len(request_bytes), timeout)
        if ret != ErrType.OK:
            self.logger.error(f"HASH fail: {ret}")
            return ret, None
        if resp[0] != HASH or len(resp) < 1 + HASH_DIGEST_SIZE:
            self.logger.debug(f"HASH: unexpected response {resp[0]:#04x}, length {len(resp)}")
            return ErrType.SYS_PROTO, None
        digest = bytes(resp[1:1 + HASH_DIGEST_SIZE])
        self.logger.debug(f"HASH: result={digest.hex()}")
        return ErrType.OK, digest

    def erase_flash(self, mem_type, start_addr, end_addr, size, timeout, sense=False, force=False):
        self.logger.debug(f"Erase flash: start_addr={hex(start_addr)}, end_addr={hex(end_addr)} size={size}")
        request_data = [FS_ERASE]
        request_data.append((mem_type & 0xFF))
        request_data.append(1 if force else 0)

        request_data.extend(list(start_addr.to_bytes(4, byteorder="little")))
        request_data.extend(list((end_addr & 0xFFFFFFFF).to_bytes(4, byteorder="little")))

        request_data.extend(list((size & 0xFFFFFFFF).to_bytes(4, byteorder="little")))

        if force:
            self.logger.warning(f"FS_ERASE: start_addr={hex(start_addr)}, end_addr={hex(end_addr)}, size={size}, mem_type={mem_type} force")
        else:
            self.logger.debug(f"FS_ERASE: start_addr={hex(start_addr)}, end_addr={hex(end_addr)}, size={size}, mem_type={mem_type}")

        request_bytes = bytearray(request_data)
        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second, is_sync=False)
        if ret != ErrType.OK:
            self.logger.warning(f"FS_ERASE start_addr={hex(start_addr)}, end_addr={hex(end_addr)}, size={size}, force={force}, fail:{ret}")
            return ret

        if sense:
            ret, sense_status = self.sense(timeout, op_code=FS_ERASE, data=start_addr)
            if ret != ErrType.OK:
                self.logger.debug(f"FS_ERASE start_addr={hex(start_addr)}, size={size} force={force} fail: {ret}")

        return ret

    def read_status_register(self, cmd, address):
        status = None

        request_data = [FS_RDSTS]
        request_data.append(cmd)
        request_data.append(address)

        self.logger.debug(f"FS_RDSTS: cmd={cmd}, address={address}")

        request_bytes = bytearray(request_data)
        ret, resp = self.send_request(request_bytes, len(request_bytes), self.setting.sync_response_timeout_in_second)
        if ret == ErrType.OK:
            if resp[0] == FS_RDSTS:
                status = resp[1]
                self.logger.debug(f"FS_RDSTS: status={status}")
            else:
                self.logger.debug(f"FS_RDSTS: got unexpected response, {resp[0]}")
                ret = ErrType.SYS_PROTO
        else:
            self.logger.debug(f"FS_RDSTS failed: {ret}")

        return ret, status

    def write_status_register(self, cmd, addr, value):
        request_data = [FS_WTSTS]
        request_data.append(cmd)
        request_data.append(addr)
        request_data.append(value)

        self.logger.debug(f"FS_WTSTS: cmd={hex(cmd)}, addr={hex(addr)}, value={hex(value)}")

        request_bytes = bytearray(request_data)
        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second, is_sync=False)
        if ret != ErrType.OK:
            self.logger.debug(f"FS_WTSTS fail: {ret}")
            return ret

        # Async command: the ACK only means the frame was queued, SENSE gets the result
        ret, _ = self.sense(self.setting.sync_response_timeout_in_second, op_code=FS_WTSTS, data=cmd)
        if ret != ErrType.OK:
            self.logger.debug(f"FS_WTSTS cmd={hex(cmd)} fail: {ret}")

        return ret

    def mark_bad_block(self, address):
        request_data = [FS_MKBAD]

        request_data.extend(list(address.to_bytes(4, byteorder="little")))
        request_bytes = bytearray(request_data)
        self.logger.debug(f"FS_MKBAD: addr={format(address, '08x')}")
        return self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second, is_sync=False)

    def check_bad_block(self, address):
        ret = ErrType.OK
        status = None

        request_data = [FS_CHKBAD]

        request_data.extend(list(address.to_bytes(4, byteorder="little")))
        request_bytes = bytearray(request_data)
        self.logger.debug(f"FS_CHKBAD: addr={format(address, '08x')}")

        ret, resp = self.send_request(request_bytes, len(request_bytes), self.setting.sync_response_timeout_in_second)
        if ret == ErrType.OK:
            if resp[0] == FS_CHKBAD:
                status = resp[1]
            else:
                self.logger.debug(f"FS_CHKBAD got unexpected response {hex(resp[0])}")
                ret = ErrType.SYS_PROTO
        else:
            self.logger.debug(f"FS_CHKBAD fail: {ret}")

        return ret, status

    def check_block_status(self, address):
        ret = ErrType.OK
        block_status = 0
        page_status = [0, 0]

        request_data = [FS_CHKBLK]

        request_data.extend(list(address.to_bytes(4, byteorder="little")))
        request_bytes = bytearray(request_data)
        self.logger.debug(f"FS_CHKBLK: addr={format(address, '08x')}")

        ret, resp = self.send_request(request_bytes, len(request_bytes), self.setting.sync_response_timeout_in_second)
        if ret == ErrType.OK:
            if resp[0] == FS_CHKBLK:
                block_status = resp[1]
                page_status[0] = ctypes.c_uint64(resp[2] + (resp[3] << 8) + (resp[4] << 16) +
                                                 (resp[5] << 24) + (resp[6] << 32) + (resp[7] << 40) +
                                                 (resp[8] << 48) + (resp[9] << 56)).value
                page_status[1] = ctypes.c_uint64(resp[10] + (resp[11] << 8) + (resp[12] << 16) +
                                                 (resp[13] << 24) + (resp[14] << 32) + (resp[15] << 40) +
                                                 (resp[16] << 48) + (resp[17] << 56)).value

                self.logger.debug(
                    f"FS_CHKBLK: block_status={hex(block_status)}, page status={format(page_status[0], '16x')} {format(page_status[1], '16x')}")
        else:
            self.logger.debug(f"FS_CHKBLK fail: {ret}")

        return ret, block_status

    def check_map_status(self, address):
        ret = ErrType.OK

        status = 0
        request_data = [FS_CHKMAP]
        request_data.extend(list(address.to_bytes(4, byteorder="little")))
        request_bytes = bytearray(request_data)
        self.logger.debug(f"FS_CHKMAP: addr={format(address, '08x')}")

        ret, resp = self.send_request(request_bytes, len(request_bytes), self.setting.sync_response_timeout_in_second)
        if ret == ErrType.OK:
            if resp[0] == FS_CHKMAP:
                status = (resp[1] + (resp[2] << 8) + (resp[3] << 16) + (resp[4] << 24)) & 0xFFFFFFFF
                self.logger.debug(f"FS_CHKMAP: status={format(status, '08x')}")
        else:
            self.logger.debug(f"FS_CHKMAP fail: {ret}")

        return ret, status

    def otp_read_map(self, cmd, address, size):
        request_data = [cmd]

        request_data.extend(list(address.to_bytes(4, byteorder="little")))

        request_data.extend(list(size.to_bytes(4, byteorder="little")))

        request_bytes = bytearray(request_data)

        ret, buf = self.send_request(request_bytes, len(request_bytes), OTP_READ_TIMEOUT_IN_SECONDS)
        if ret == ErrType.OK:
            if buf[0] == cmd:
                self.logger.debug(f"Otp read: {buf[0]}")
                return ret, buf[1:-1]
            else:
                self.logger.debug(f"Otp read fail: unexpected response {buf[0]}")
                ret = ErrType.SYS_PROTO

        return ret, buf

    def otp_write_map(self, cmd, address, size, data):
        request_data = [cmd]

        request_data.extend(list(address.to_bytes(4, byteorder="little")))

        request_data.extend(list(size.to_bytes(4, byteorder="little")))

        for idx in range(size):
            request_data.append(data[idx])

        request_bytes = bytearray(request_data)

        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second, is_sync=False)
        if ret != ErrType.OK:
            return ret

        # The ACK only means the frame is received: the floader programs the OTP (and prints
        # its OTP log) afterwards, so wait before the SENSE, then check the execute status
        time.sleep(OTP_WRITE_DELAY_IN_SECONDS)
        ret, _ = self.sense(self.setting.sync_response_timeout_in_second, op_code=cmd, data=0)

        return ret

    def otp_read_physical_map(self, address, size):
        self.logger.debug(f"OTP_RRAW: addr={hex(address)}, size={size}")

        ret, buf = self.otp_read_map(OTP_RRAW, address, size)
        if ret == ErrType.OK:
            self.logger.debug(f"OTP_RRAW: {buf}")
            self.logger.debug("OTP_RRAW done")
        else:
            self.logger.debug(f"OTP_RRAW fail: {ret}")

        return ret, buf

    def otp_write_physical_map(self, address, size, data):
        self.logger.debug(f"OTP_WRAW: addr={hex(address)}, size={size}, data={data}")

        ret = self.otp_write_map(OTP_WRAW, address, size, data)
        if ret == ErrType.OK:
            self.logger.debug("OTP_WRAW done")
        else:
            self.logger.debug(f"OTP_WRAW fail: {ret}")

        return ret

    def otp_write_physical_byte(self, address, byte_value):
        """Write a single physical-OTP byte directly (OTP_WRAW) and wait for its
        SENSE. OTP programs 1->0 only, so callers wanting to change individual bits must
        read the byte first and pass the full intended value (see
        burn_security_enable_bit)."""
        self.logger.debug(f"OTP_WRAW: addr={hex(address)}, byte=0x{byte_value:02x}")

        request_data = [OTP_WRAW]
        request_data.extend(list(address.to_bytes(4, byteorder="little")))
        request_data.extend(list((1).to_bytes(4, byteorder="little")))
        request_data.append(byte_value & 0xFF)

        request_bytes = bytearray(request_data)
        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second, is_sync=False)
        if ret != ErrType.OK:
            self.logger.debug(f"OTP_WRAW fail: {ret}")
            return ret

        ret, _ = self.sense(self.setting.sync_response_timeout_in_second, op_code=OTP_WRAW, data=0)
        if ret == ErrType.OK:
            self.logger.debug("OTP_WRAW done")
        else:
            self.logger.debug(f"OTP_WRAW fail: {ret}")

        return ret

    def otp_read_logical_map(self, address, size):
        self.logger.debug(f"OTP_RMAP: addr={hex(address)}, size={size}")

        ret, buf = self.otp_read_map(OTP_RMAP, address, size)
        if ret == ErrType.OK:
            self.logger.debug(f"OTP_RMAP: {buf}")
            self.logger.debug("OTP_RMAP done")
        else:
            self.logger.debug(f"OTP_RMAP fail: {ret}")

        return ret, buf

    def otp_write_logical_map(self, address, size, data):
        self.logger.debug(f"OTP_WMAP: addr={hex(address)}, size={size}, data={data}")

        ret = self.otp_write_map(OTP_WMAP, address, size, data)
        if ret == ErrType.OK:
            self.logger.debug("OTP_WMAP done")
        else:
            self.logger.debug(f"OTP_WMAP fail: {ret}")

        return ret

    def key_prog(self, key_type, lock, address, key_data=b"", raw_data=b"", enc_data=b""):
        request_data = [KEY_PROG]
        request_data.append(key_type & 0xFF)
        request_data.append(lock & 0xFF)
        request_data.extend(list(address.to_bytes(4, byteorder="little")))

        for data in (key_data, raw_data, enc_data):
            request_data.extend(list(len(data).to_bytes(4, byteorder="little")))
            request_data.extend(data)

        request_bytes = bytearray(request_data)
        self.logger.debug(
            f"KEY_PROG: type={key_type}, lock={lock}, addr={hex(address)}, key_len={len(key_data)}, raw_len={len(raw_data)}, enc_len={len(enc_data)}")
        ret, _ = self.send_request(request_bytes, len(request_bytes), self.setting.async_response_timeout_in_second,
                                   is_sync=False)
        if ret != ErrType.OK:
            self.logger.error(f"KEY_PROG request fail: {ret}")
            return ret

        ret, _ = self.sense(self.setting.sync_response_timeout_in_second, op_code=KEY_PROG, data=address)
        if ret != ErrType.OK:
            self.logger.error(f"KEY_PROG fail: {ret}")

        return ret

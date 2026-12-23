#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0

import io
import os
import sys
import time
from collections import deque

from .errno import *
from .rtk_utils import *

STX = 0x02  # Transfer data
EOT = 0x04  # End of transfer
BAUDSET = 0x05  # For handshake
BAUDCHK = 0x07  # For handshake, only for UART
ACK = 0x06  # Acknowledge
NAK = 0x15  # Negativ acknowledge
CAN = 0x18  # Cancel transfer, only for UART
ESC = 0x1B  # Cancel transfer

STX_BASE_LEN = 8
STX_UART_RAM_DATA_LEN = 1024
STX_USB_RAM_DATA_LEN = 2048
STX_MAX_LEN = STX_BASE_LEN + STX_USB_RAM_DATA_LEN
FloaderSizeLimit = 1024 * 1024  # 1MB

StxBaseLen = 1024
StxUartDataLen = 1024
StxUsbDataLen = 2048
StxMaxDataLen = StxBaseLen + StxUsbDataLen
DEFAULT_TIMEOUT = 0.5
STX_TIMEOUT = 1
BAUDCHK_POLL_TIMEOUT = 0.05
# STX frames queued on AmebaRemoteService ahead of the ROM ACK, see RomHandler._queue_stx()
REMOTE_STX_QUEUE_DEPTH = 4

FloaderDictionary = "Devices/Floaders"


class RomHandler(object):
    def __init__(self, ameba_obj, padding="FF"):
        self.ameba = ameba_obj
        self.serial_port = ameba_obj.serial_port
        self.logger = ameba_obj.logger
        self.profile = ameba_obj.profile_info
        self.baudrate = ameba_obj.baudrate
        self.is_usb = ameba_obj.is_usb
        self.stx_packet_no = 1
        self.padding = padding
        self.setting = ameba_obj.setting
        # STX frames queued on AmebaRemoteService, not yet ACKed by the ROM, see _queue_stx()
        self._stx_queued = deque()

    def get_baudrate_idx(self, rate):
        ''' rom built-in rate table '''
        return {
            110: 0,
            300: 1,
            600: 2,
            1200: 3,
            2400: 4,
            4800: 5,
            9600: 6,
            14400: 7,
            19200: 8,
            28800: 9,
            38400: 10,
            57600: 11,
            76800: 12,
            115200: 13,
            128000: 14,
            153600: 15,
            230400: 16,
            380400: 17,
            460800: 18,
            500000: 19,
            921600: 20,
            1000000: 21,
            1382400: 22,
            1444400: 23,
            1500000: 24,
            1843200: 25,
            2000000: 26,
            2100000: 27,
            2764800: 28,
            3000000: 29,
            3250000: 30,
            3692300: 31,
            3750000: 32,
            4000000: 33,
            6000000: 34
        }.get(rate, 13)

    def send_request(self, request, length, timeout):
        ret = ErrType.SYS_UNKNOWN
        response = []

        try:
            for retry in range(2):
                if self.ameba.is_cancelled():
                    return ErrType.SYS_CANCEL
                if retry > 0:
                    self.logger.debug(f"Request retry {retry}#: len={length}, payload={request.hex()}")
                else:
                    self.logger.debug(f"Request: len={length}, payload={request.hex()}")

                self.serial_port.flushInput()
                self.serial_port.flushOutput()

                self.ameba.write_bytes(request)

                for resp_retry in range(3):
                    ret, ch = self.ameba.read_bytes(timeout)
                    if ret != ErrType.OK:
                        self.logger.debug(f"Reponse error: {ret}")
                        break

                    if ch[0] == ACK:
                        self.logger.debug(f"Response ACK")
                        break
                    elif ch[0] == NAK:
                        ret = ErrType.SYS_NAK
                        self.logger.debug(f"Response NAK")
                        continue
                    elif ch[0] == CAN:
                        ret = ErrType.SYS_CANCEL
                        self.logger.debug(f"Response CAN")
                        break
                    elif ch[0] == ErrType.DEV_LENGTH.value:
                        ret = ErrType.DEV_LENGTH
                        self.logger.debug(f"Response ErrType.DEV_LENGTH")
                        break
                    else:
                        ret = ErrType.SYS_PROTO
                        self.logger.debug(f"Unexpected reponse: 0x{ch.hex()}")
                        continue

                if ret == ErrType.OK or ret == ErrType.SYS_CANCEL or ret == ErrType.DEV_LENGTH:
                    break
                else:
                    time.sleep(self.setting.request_retry_interval_second)
        except Exception as err:
            self.logger.error(f"Send request exception: {err}")
            ret = ErrType.SYS_CANCEL if self.ameba.is_cancelled() else ErrType.SYS_IO

        return ret

    def reset(self):
        self.stx_packet_no = 1
        self.baudset_acked = False
        self._stx_queued.clear()

    def handshake(self, check_alive=True, baudset_timeout=DEFAULT_TIMEOUT, retry_count=2):
        """check_alive=False: the caller already got the ROM NAK, see Ameba.handshake_on_rom_nak().
        self.baudset_acked tells whether the ROM ACKed BAUDSET, i.e. is in download mode."""
        ret = ErrType.OK
        self.baudset_acked = False
        self.logger.debug(f"Handshake via {'USB' if self.is_usb else 'UART'}")
        index = self.get_baudrate_idx(self.baudrate)

        if (not self.is_usb) and check_alive:
            ret = self.check_alive()
            if ret != ErrType.OK:
                self.logger.debug(f"Handshake fail: device not alive")
                return ret

        retry = 0
        while retry < retry_count:
            if retry > 0:
                self.logger.debug(f"Handshake retry {retry}#")

            retry += 1

            if self.setting.switch_baudrate_at_floader == 0:
                self.logger.debug(f"BAUDSET: {index} ({self.baudrate})")
                _bytes = [BAUDSET]
                _bytes.append(index)
                cmd = bytearray(_bytes)

                ret = self.send_request(cmd, 2, baudset_timeout)
                if ret == ErrType.OK:
                    self.baudset_acked = True
                    self.logger.debug(f"BAUDSET ok")
                elif ret == ErrType.DEV_LENGTH:
                    self.logger.debug(f"Device not in rom download mode")
                    break
                else:
                    self.logger.debug(f"BAUDSET fail: {ret}")
                    continue

                if self.is_usb:
                    break

                # The ROM switches right after the ACK is sent (xmodem_handshake()), BAUDCHK is
                # polled with a short timeout instead of a fixed baudrate switch delay
                ret = self.ameba.switch_baudrate(self.baudrate, 0)
                if ret != ErrType.OK:
                    continue

                self.logger.debug(f"BAUDCHK")
                ret = self.poll_baudchk()
                if ret == ErrType.OK:
                    self.logger.debug("BAUDCHK ok")
                    break
                else:
                    self.logger.error(f"BAUDCHK fail: {ret}")
            else:
                if self.is_usb:
                    self.logger.debug(f"BAUDSET")
                    _bytes = [BAUDSET]
                    _bytes.append(index)
                    cmd = bytearray(_bytes)
                    ret = self.send_request(cmd, 2, DEFAULT_TIMEOUT)
                    if ret == ErrType.OK:
                        self.logger.debug(f"Baudset ok")
                        break
                    elif ret == ErrType.DEV_LENGTH:
                        self.logger.debug(f"Device not in rom download mode")
                        break
                    else:
                        self.logger.debug(f"Baudset fail: {ret}")
                else:
                    self.logger.debug("BAUDCHK")
                    ret = self.send_request(BAUDCHK.to_bytes(1, byteorder="little"), 1, DEFAULT_TIMEOUT)
                    if ret == ErrType.OK:
                        self.logger.debug(f"Baudchk ok")
                        break
                    else:
                        self.logger.debug(f"Baudchk fail: {ret}")

        if ret == ErrType.OK or ret == ErrType.DEV_LENGTH:
            self.logger.debug("Handshake done")
        else:
            self.logger.debug(f"Handshake fail: {ret}")

        return ret

    def poll_baudchk(self):
        """Send BAUDCHK until ACK, within the former baudrate switch delay plus DEFAULT_TIMEOUT.
        An early BAUDCHK lost during the switch is ignored by the ROM (bytes received while
        switching are dropped as garbage, the ROM goes back to sending NAK and the handshake)."""
        deadline = time.monotonic() + self.setting.baudrate_switch_delay_in_second + DEFAULT_TIMEOUT
        ret = ErrType.SYS_UNKNOWN
        while time.monotonic() < deadline:
            self.serial_port.flushInput()
            self.ameba.write_bytes(BAUDCHK.to_bytes(1, byteorder="little"))
            ret, ch = self.ameba.read_bytes(BAUDCHK_POLL_TIMEOUT)
            if ret == ErrType.OK:
                if ch[0] == ACK:
                    return ErrType.OK
                ret = ErrType.SYS_PROTO
                self.logger.debug(f"BAUDCHK: unexpected response 0x{ch.hex()}")
        return ret

    def normalize_log_bytes(self, data: bytes) -> str:
        out = []
        i = 0
        while i < len(data):
            b = data[i]
            if b == 0x0D:  # CR
                # 如果下一个是 LF，合并
                if i + 1 < len(data) and data[i + 1] == 0x0A:
                    i += 1
                out.append('\n')
            elif b == 0x0A:  # LF
                out.append('\n')
            elif b == 0x09:  # TAB
                out.append('\t')
            elif b == 0x07:  # BEL
                out.append('\a')
            elif 0x20 <= b <= 0x7E:  # 标准ASCII字符（可打印字符）
                out.append(chr(b))
            else:  # 控制字符或非ASCII字符
                out.append(f'\\x{b:02x}')
            i += 1
        return ''.join(out)

    def check_alive(self):
        all_data = bytearray()
        start_time = time.monotonic()
        found_nak = False

        while time.monotonic() - start_time < self.setting.rom_check_alive_timeout_in_second:
            ret, ch = self.ameba.read_bytes(0.05, 1)  # 探测是否有字节到达
            if ret == ErrType.OK and ch:
                all_data.extend(ch)
                if ch[0] == NAK:
                    found_nak = True
                    break

                # 进入加速吸收阶段：在一个短窗口内尽可能多读，避免漏掉硬故障长日志
                absorb_until = time.monotonic() + 0.3
                # 逐步尝试较大的 size，提高吞吐
                while time.monotonic() < absorb_until:
                    progressed = False
                    for size in (256, 128, 64):
                        ret2, chunk = self.ameba.read_bytes(0.02, size)
                        # 超时时 read_bytes 仍返回已读到的部分数据，NAK 可能就在其中，不能丢
                        if ret2 in (ErrType.OK, ErrType.DEV_TIMEOUT) and chunk:
                            all_data.extend(chunk)
                            progressed = True
                            # 快速检查 NAK（如果协议中 NAK 是单字节，可在大块内检查）
                            if NAK in chunk:
                                found_nak = True
                                break
                        elif ret2 != ErrType.DEV_TIMEOUT:
                            self.logger.debug(f"Read error during absorb: {ret2}")
                    if found_nak:
                        break
                    # 如果本轮没有进展，稍微歇一会再吸收，避免忙等
                    if not progressed:
                        time.sleep(0.005)
                if found_nak:
                    break

            elif ret != ErrType.DEV_TIMEOUT:
                self.logger.debug(f"Read error during check_alive: {ret}")
            else:
                time.sleep(0.002)

            # 输出收集到的日志（既打印可读版本，也可选存原始）
        if all_data:
            readable = self.normalize_log_bytes(bytes(all_data))
            self.logger.debug("Check alive collected bytes (readable):\n" + readable)
            # 可选：将原始 bytes 写文件留存
            # with open("device_crash_dump.bin", "wb") as f:
            #     f.write(all_data)

            # 返回协议结果
        if found_nak:
            ret = ErrType.OK
        else:
            if all_data:
                # 将错误日志中的十六进制数据改为打印可读的ASCII码
                readable = self.normalize_log_bytes(bytes(all_data))
                self.logger.debug(f"Check alive error, expect NAK, get:\n{readable}")
                ret = ErrType.SYS_PROTO
            else:
                self.logger.debug("Check alive error, no data received")
                ret = ErrType.SYS_PROTO

        return ret

    def _build_stx(self, address, data_bytes):
        stx_data = [STX]
        stx_data.append(self.stx_packet_no & 0xFF)
        stx_data.append((~self.stx_packet_no) & 0xFF)

        stx_data.extend(list(address.to_bytes(4, byteorder='little')))

        stx_bytes = bytearray(stx_data)
        stx_bytes += data_bytes

        checksum = sum(stx_bytes[3:]) % 256
        stx_bytes += checksum.to_bytes(1, byteorder="little")
        return stx_bytes

    def _use_stx_queue(self):
        # AmebaRemoteService write queue with a per frame ACK byte: the server writes the next STX frame as
        # soon as it reads the ROM ACK of the one before, without the client round trip
        return (not self.is_usb) and getattr(self.serial_port, "supports_write_queue_ack", False)

    def transfer(self, address, data_bytes):
        self.logger.debug(f"STX {self.stx_packet_no}#: addr={hex(address)}")
        stx_bytes = self._build_stx(address, data_bytes)

        if self._use_stx_queue():
            return self._queue_stx(stx_bytes)

        ret = self.send_request(stx_bytes, len(stx_bytes), STX_TIMEOUT)
        if ret == ErrType.OK:
            self.logger.debug(f"STX {self.stx_packet_no}# done")
            self.stx_packet_no += 1
        else:
            self.logger.debug(f"STX {self.stx_packet_no}# fail: {ret}")

        return ret

    def _queue_stx(self, stx_bytes):
        """Queue an STX frame on AmebaRemoteService, keeping at most REMOTE_STX_QUEUE_DEPTH of them not ACKed.
        The server still writes one frame at a time, right after the ROM ACK of the one before, as the ROM
        xmodem receives one frame at a time."""
        if self.ameba.is_cancelled():
            return ErrType.SYS_CANCEL
        try:
            if not self._stx_queued:
                self.serial_port.flushInput()
            self.serial_port.queue_write(bytes(stx_bytes), ack=ACK)
        except Exception as err:
            self.logger.debug(f"Queue STX exception: {err}")
            return ErrType.SYS_CANCEL if self.ameba.is_cancelled() else ErrType.SYS_IO
        self._stx_queued.append(stx_bytes)
        self.stx_packet_no += 1
        if len(self._stx_queued) >= REMOTE_STX_QUEUE_DEPTH:
            return self._wait_stx_queued(len(self._stx_queued) - REMOTE_STX_QUEUE_DEPTH + 1)
        return ErrType.OK

    def _wait_stx_queued(self, count=None):
        """Wait the ROM ACK of the oldest count queued STX frames (all by default). On any other response (NAK,
        boot log, ...) or none, the server dropped the frames queued after: reset its queue and resend them from
        the first one without ACK with send_request(), stop and wait as before. A frame the ROM already took is
        ACKed and dropped again by the ROM (frame number below the expected one), so resending it is safe."""
        port = self.serial_port
        count = len(self._stx_queued) if count is None else count
        while count > 0 and self._stx_queued:
            deadline = time.monotonic() + STX_TIMEOUT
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
                self.logger.debug(f"Queued STX response exception: {err}")
                self._stx_queued.clear()
                return ErrType.SYS_CANCEL if self.ameba.is_cancelled() else ErrType.SYS_IO
            if self.ameba.is_cancelled():
                self._stx_queued.clear()
                return ErrType.SYS_CANCEL
            if byte == ACK:
                self._stx_queued.popleft()
                count -= 1
                continue

            resend = list(self._stx_queued)
            self._stx_queued.clear()
            try:
                port.queue_reset()
            except Exception as err:
                self.logger.debug(f"Queue reset exception: {err}")
                return ErrType.SYS_IO
            self.logger.debug(f"Queued STX response {'timeout' if byte is None else hex(byte)}, resend {len(resend)} frames")
            for stx_bytes in resend:
                ret = self.send_request(stx_bytes, len(stx_bytes), STX_TIMEOUT)
                if ret != ErrType.OK:
                    self.logger.debug(f"STX {stx_bytes[1]}# resend fail: {ret}")
                    return ret
            return ErrType.OK
        return ErrType.OK

    def end_transfer(self):
        # All STX frames must be ACKed before EOT: the ROM boots the floader on it
        if self._stx_queued:
            ret = self._wait_stx_queued()
            if ret != ErrType.OK:
                return ret
        self.logger.debug(f"EOT")
        return self.send_request(EOT.to_bytes(1, byteorder="little"), 1, DEFAULT_TIMEOUT)

    def abort(self):
        # Drop the STX frames still queued on the server, so that ESC is the next byte on the wire
        if self._stx_queued:
            self._stx_queued.clear()
            try:
                self.serial_port.queue_reset()
            except Exception as err:
                self.logger.debug(f"Queue reset exception: {err}")
        self.logger.debug(f"ESC")
        self.send_request(ESC.to_bytes(1, byteorder="little"), 1, DEFAULT_TIMEOUT)

    def get_page_aligned_size(self, size, page_size):
        result = size

        if (size % page_size) != 0:
            result = (size // page_size + 1) * page_size

        return result

    def get_floader_path(self):
        floader_path = None

        if self.profile.floader:
            floader_path = os.path.realpath(os.path.join(RtkUtils.get_executable_root_path(), FloaderDictionary, self.profile.floader))

        if floader_path is None:
            self.logger.error("Flashloader not specified in device profile")
        elif not os.path.exists(floader_path):
            self.logger.error(f"Flashloader not exists: {floader_path}")

        return floader_path

    def download_floader(self):
        ret = ErrType.OK
        page_size = StxUsbDataLen if self.is_usb else StxUartDataLen
        self.reset()

        floader = self.get_floader_path()
        if floader is None:
            return ErrType.SYS_PARAMETER
        with open(floader, 'rb') as stream:
            floader_content = stream.read()

        floader_size = len(floader_content)
        if floader_size > FloaderSizeLimit:
            self.logger.error(f"Invalid floader {floader} with too large size: {floader_size}")
            return ErrType.SYS_OVERRANGE

        _baud_bytes = self.serial_port.baudrate.to_bytes(4, byteorder='little')

        datas = io.BytesIO(floader_content)
        data_bytes = datas.read(floader_size)

        data_bytes += _baud_bytes

        # Align on the FULL payload (floader + appended baudrate), otherwise a
        # floader whose size is an exact multiple of page_size leaves the 4-byte
        # baudrate in the next (untransferred) page, so the device reads a garbage
        # baudrate and the floader handshake times out.
        floader_aligned_size = self.get_page_aligned_size(len(data_bytes), page_size)
        data_bytes = data_bytes.ljust(floader_aligned_size, b"\x00")

        idx = 0
        floader_addr = self.profile.floader_address
        while idx < floader_aligned_size:
            trans_data = data_bytes[idx:idx+page_size]
            ret = self.transfer(floader_addr, trans_data)
            if ret != ErrType.OK:
                return ret
            idx += page_size
            floader_addr += page_size

        ret = self.end_transfer()
        if ret != ErrType.OK:
            if self.profile.is_amebaz():
                # AmebaZ would tx ACK after rx EOT but would not wait tx ACK done, so in low baudrate(115200...),
                # ACK will not be received
                # This issue has been fixed after AmebaD
                ret = ErrType.OK

        return ret

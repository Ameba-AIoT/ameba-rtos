#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0

import os
import sys
import signal
import argparse
import base64
import json
import re
import time
import logging
import threading
from copy import deepcopy

from base import *
from base import port_scanner
import version_info

MinSupportedDeviceProfileVersion = (1, 1, 0)
setting_file = "Settings.json"
_crash_logger = None
_cancel_requested = threading.Event()


def _handle_interrupt_signal(signum, frame):
    _cancel_requested.set()


class FlashWatchdog:
    class HeartbeatFilter(logging.Filter):
        def __init__(self, watchdog, port_name):
            super().__init__()
            self.watchdog = watchdog
            self.port_name = port_name

        def filter(self, record):
            if record.thread == threading.get_ident():
                self.watchdog.heartbeat(self.port_name)
            return True

    def __init__(self, logger, ports, timeout_seconds):
        self.logger = logger
        self.timeout_seconds = timeout_seconds
        self.stop_event = threading.Event()
        self.timed_out_ports = set()
        self._thread = None
        self._lock = threading.Lock()
        now = time.monotonic()
        self._last_progress = {str(port): now for port in ports}
        self._active_ports = set(self._last_progress)
        self._filters = []

    def attach_logger(self, logger, port_name):
        heartbeat_filter = self.HeartbeatFilter(self, str(port_name))
        logger.addFilter(heartbeat_filter)
        self._filters.append((logger, heartbeat_filter))

    def heartbeat(self, port_name):
        port_name = str(port_name)
        with self._lock:
            if port_name in self._active_ports:
                self._last_progress[port_name] = time.monotonic()
                self.timed_out_ports.discard(port_name)

    def finish(self, port_name):
        with self._lock:
            self._active_ports.discard(str(port_name))

    def start(self):
        self._thread = threading.Thread(
            target=self._run, name="flash-watchdog", daemon=True)
        self._thread.start()

    def stop(self):
        self.stop_event.set()
        if self._thread is not None:
            self._thread.join(timeout=2)
        for logger, heartbeat_filter in self._filters:
            logger.removeFilter(heartbeat_filter)
        self._filters.clear()

    def _run(self):
        poll_interval = min(1.0, self.timeout_seconds)
        while not self.stop_event.wait(poll_interval):
            now = time.monotonic()
            timed_out = []
            with self._lock:
                for port_name in self._active_ports:
                    elapsed = now - self._last_progress[port_name]
                    if (elapsed >= self.timeout_seconds
                            and port_name not in self.timed_out_ports):
                        self.timed_out_ports.add(port_name)
                        timed_out.append((port_name, elapsed))

            for port_name, elapsed in timed_out:
                dump_all_thread_tracebacks(
                    self.logger,
                    f"[{port_name}] no log activity for {elapsed:.1f}s")


def convert_mingw_path_to_windows(mingw_path):
    drive_match = re.match(r'^/([a-zA-Z])/', mingw_path)
    if drive_match:
        drive_letter = drive_match.group(1).upper() + ":\\"
        windows_path_tail = mingw_path[3:]
    else:
        drive_letter = ""
        windows_path_tail = mingw_path

    windows_path_tail = windows_path_tail.replace('/', '\\')

    windows_path = drive_letter + windows_path_tail

    return windows_path


def sys_exit(logger, status, ret):
    if status:
        logger.info(f"Finished PASS")  # customized, do not modify
        sys.exit(0)
    else:
        logger.error(f"Finished FAIL: {ret}")  # customized, do not modify
        sys.exit(1)


def decoder_partition_string(partition_table_base64):
    try:
        if partition_table_base64 is None:
            return None
        partition_value = base64.b64decode(partition_table_base64).decode("utf-8")
        partition_list = json.loads(partition_value)
        return partition_list
    except Exception as err:
        raise argparse.ArgumentTypeError("Invalid partition table format with base64") from err


def normalize_flash_address(address, legacy_nand, logger, name):
    """Return a flash address of the device profile layout, based at 0x08000000 for both
    NOR and NAND. With '-m nand', an address below 0x08000000 is taken as the NAND physical
    offset of the previous versions and rebased, so existing scripts keep working."""
    if legacy_nand and address < MemoryInfo.FLASH_BASE_ADDRESS:
        rebased = MemoryInfo.to_profile_address(address, MemoryInfo.MEMORY_TYPE_NAND)
        logger.warning(f"{name} 0x{address:08X} is taken as a NAND physical offset and rebased to "
                       f"0x{rebased:08X}, NAND addresses are based at 0x{MemoryInfo.FLASH_BASE_ADDRESS:08X} now")
        return rebased
    return address


def normalize_partition_table(partition_table, legacy, logger):
    """Convert a --partition-table to the device profile partition types and addresses.

    The table has no version, so the MemoryType is told by the call, as ImageTool does for
    a device profile by its version:
    * With -m (the previous versions, e.g. tools/scripts/flash.py): the legacy floader memory
      type RAM/NOR/NAND/VENDOR = 0/1/2/3, mapped to RAM/FLASH/FLASH/SECOND FLASH, and a NAND
      entry rebased from its physical offset to 0x08000000.
    * Without -m: the partition type RAM/FLASH/SECOND FLASH = 0/1/2, flash based at 0x08000000.
      A FLASH entry below 0x08000000 is a legacy table: refused, it would be downloaded to
      the wrong address."""
    images = []
    for img_info in partition_table:
        image = ImageInfo(**img_info)
        name = os.path.basename(image.image_name)
        if legacy:
            if not (MemoryInfo.MEMORY_TYPE_RAM <= image.memory_type <= MemoryInfo.MEMORY_TYPE_VENDOR):
                raise ValueError(f"Invalid memory type {image.memory_type} for {name}")
            start, end = image.start_address, image.end_address
            if MemoryInfo.upgrade_legacy_image(image) and \
                    (image.start_address != start or image.end_address != end):
                logger.warning(f"{name} 0x{start:08X}-0x{end:08X} is taken as a NAND physical offset and rebased "
                               f"to 0x{image.start_address:08X}-0x{image.end_address:08X}, NAND addresses are "
                               f"based at 0x{MemoryInfo.FLASH_BASE_ADDRESS:08X} now")
        else:
            if not (MemoryInfo.PARTITION_TYPE_RAM <= image.memory_type <= MemoryInfo.MAX_PARTITION_TYPE):
                raise ValueError(f"Invalid partition type {image.memory_type} for {name}, "
                                 f"RAM/FLASH/SECOND FLASH = 0/1/2, add -m for the legacy memory type")
            # 2 is NAND in a legacy table and SECOND FLASH now: cannot be told from the table
            if image.memory_type == MemoryInfo.PARTITION_TYPE_SECOND_FLASH:
                logger.warning(f"{name} is taken as SECOND FLASH (partition type 2), add -m nand if it is "
                               f"a legacy NAND entry")
            # SECOND FLASH is another flash, not based at 0x08000000
            if image.memory_type == MemoryInfo.PARTITION_TYPE_FLASH and \
                    image.start_address < MemoryInfo.FLASH_BASE_ADDRESS:
                raise ValueError(f"Flash address 0x{image.start_address:08X} of {name} is below "
                                 f"0x{MemoryInfo.FLASH_BASE_ADDRESS:08X}: add -m nand for a legacy NAND "
                                 f"physical offset, or use the address based at 0x{MemoryInfo.FLASH_BASE_ADDRESS:08X}")
        images.append(image)
    return images


FLASH_SR_NAMES = ("SR1", "SR2", "SR3")
# Registers read by --read-flash-status without REG
FLASH_SR_DEFAULT_READ = ("SR1", "SR2")


def parse_flash_sr_writes(option, items):
    """[REG=VALUE[/MASK], ...] of --write-flash-status -> [(REG, value, mask or None)], in the given order.
    Raises ValueError with the bad argument."""
    writes = []
    for item in items:
        name, sep, text = item.partition("=")
        reg = name.strip().upper()
        if not sep or not reg or not text:
            raise ValueError(f"{option}: REG=VALUE[/MASK] expected, got {item}")
        if reg not in FLASH_SR_NAMES:
            raise ValueError(f"{option}: unknown register {name}, expect one of {', '.join(FLASH_SR_NAMES)}")
        parts = text.split("/")
        if len(parts) > 2:
            raise ValueError(f"{option} {reg}: VALUE[/MASK] expected, got {text}")
        nums = []
        for part in parts:
            try:
                num = int(part, 16)
            except ValueError:
                raise ValueError(f"{option} {reg}: {part} is not a hex byte")
            if not 0 <= num <= 0xFF:
                raise ValueError(f"{option} {reg}: {part} is out of 0x00~0xFF")
            nums.append(num)
        writes.append((reg, nums[0], nums[1] if len(nums) == 2 else None))
    return writes


def parse_padding_byte(value):
    value = value.strip()
    if value.lower().startswith("0x"):
        value = value[2:]
    if not re.fullmatch(r"[0-9a-fA-F]{2}", value):
        raise argparse.ArgumentTypeError("padding must be one hexadecimal byte (00-FF)")
    return int(value, 16)


# --- add remote server params ---
def flash_process_entry(profile_info, serial_port, serial_baudrate, image_dir, settings, images_info,
                        chip_erase,
                        memory_type, memory_info, download,
                        log_level, log_f,
                        read_wifimac=False,
                        key_prog_specs=None,
                        sec_en_bits=None,
                        remote_server=None, remote_port=None, remote_password=None,
                        cancel_event=None, active_handlers=None, active_handlers_lock=None,
                        flash_reg_op=None, flash_sr_force=False, verify=False):
    logger = create_logger(serial_port, log_level=log_level, file=log_f)

    try:
        ameba = Ameba(profile_info, serial_port, serial_baudrate, image_dir, settings, logger,
                      download_img_info=images_info,
                      chip_erase=chip_erase,
                      memory_type=memory_type,
                      erase_info=memory_info,
                      remote_server=remote_server,
                      remote_port=remote_port,
                      remote_password=remote_password,
                      cancel_event=cancel_event)
    except SystemExit:
        raise
    except Exception:
        if cancel_event is not None and cancel_event.is_set():
            sys_exit(logger, False, ErrType.SYS_CANCEL)
        raise
    if active_handlers is not None:
        with active_handlers_lock:
            active_handlers[str(serial_port)] = ameba

    def prepare_with_flash_size_check(ameba, operation):
        # Flash: check the SPIC address mode in OTP against the flash size, and reburn
        # if it was programmed (by check_supported_flash_size() or set_boot_flash_type()).
        # NOR only, skipped inside on NAND: the flash type is only known after QUERY.
        if memory_type != MemoryInfo.PARTITION_TYPE_RAM:
            ret, is_reburn = ameba.check_supported_flash_size()
            if ret != ErrType.OK:
                logger.error(f"Check supported flash size fail")
                sys_exit(logger, False, ret)

            if is_reburn:
                ameba.clean_up()
                # reset with remote params
                ameba = Ameba(profile_info, serial_port, serial_baudrate, image_dir, settings, logger,
                              download_img_info=images_info,
                              chip_erase=chip_erase,
                              memory_type=memory_type,
                              erase_info=memory_info,
                              remote_server=remote_server,
                              remote_port=remote_port,
                              remote_password=remote_password,
                              cancel_event=cancel_event)
                if active_handlers is not None:
                    with active_handlers_lock:
                        active_handlers[str(serial_port)] = ameba

                logger.info(f"Re-prepare for reburn...")
                ret = ameba.prepare()
                if ret != ErrType.OK:
                    logger.error(f"{operation} prepare fail")
                    sys_exit(logger, False, ret)
            else:
                ret = ameba.show_device_info()
                if ret != ErrType.OK:
                    sys_exit(logger, False, ret)
        else:
            logger.info(f"Prepare for {operation.lower()}...")
            ret = ameba.prepare()
            if ret != ErrType.OK:
                logger.error(f"{operation} prepare fail")
                sys_exit(logger, False, ret)
        return ameba

    def exit_with_flash_lock_restored(flash_status, ret):
        # Restore the block protection before reporting the failure: a retry would find
        # the flash unlocked, so nothing would restore it any more
        ameba.restore_flash_lock(flash_status)
        sys_exit(logger, False, ret)

    if download:
        # download
        if not ameba.check_protocol_for_download():
            ret = ErrType.SYS_PROTO
            sys_exit(logger, False, ret)

        ameba = prepare_with_flash_size_check(ameba, "Download")

        # Verify the images before KEY_PROG: the key may be locked in OTP for good,
        # so do not program it for a download that cannot run
        ret = ameba.verify_images()
        if ret != ErrType.OK:
            sys_exit(logger, False, ret)

        if not ameba.is_all_ram:
            ret = ameba.post_verify_images()
            if ret != ErrType.OK:
                sys_exit(logger, False, ret)

        # Merged single-session KEY_PROG: program the key(s) in the SAME floader
        # session as the encrypted download.  The floader caches each key in RAM
        # and encrypts/verifies with that copy (SW-AES), so no board reset is
        # needed between key programming and the encrypted write.
        if key_prog_specs:
            for idx, spec in enumerate(key_prog_specs):
                logger.info(f"Program key {idx + 1}/{len(key_prog_specs)} at "
                            f"{hex(spec['address'])} (same session as download)...")
                ret = ameba.burn_key(**spec)
                if ret != ErrType.OK:
                    logger.error(f"Program key at {hex(spec['address'])} fail")
                    sys_exit(logger, False, ret)

        flash_status = FlashBPS()
        try:
            if not ameba.is_all_ram:
                ret = ameba.check_and_process_flash_lock(flash_status)
                if ret != ErrType.OK:
                    logger.error("Download image fail")
                    exit_with_flash_lock_restored(flash_status, ret)

            logger.info(f"Image download start...")  # customized, do not modify
            ret = ameba.download_images()
            if ret != ErrType.OK:
                logger.error("Download image fail")
                exit_with_flash_lock_restored(flash_status, ret)

            ret = ameba.restore_flash_lock(flash_status)
            if ret != ErrType.OK:
                sys_exit(logger, False, ret)
        finally:
            # Exception raised in between
            ameba.restore_flash_lock(flash_status)

        # Enable security features last: the write is irreversible, so it must not
        # happen until the firmware it protects is verified on flash. Enabling RSIP
        # before a successful download would leave the device unable to boot.
        if sec_en_bits:
            for name, phy_bit in sec_en_bits:
                ret = ameba.burn_security_enable_bit(name, phy_bit)
                if ret != ErrType.OK:
                    sys_exit(logger, False, ret)

        ret = ameba.post_process()
        if ret != ErrType.OK:
            logger.error("Post process fail")
            sys_exit(logger, False, ret)
    elif verify:
        # Verify only: no flash type switch nor OTP write (prepare() instead of the flash size
        # check of the download), and no reset afterwards, as for read-wifimac
        ret = ameba.prepare()
        if ret != ErrType.OK:
            logger.error("Prepare for verify fail")
            sys_exit(logger, False, ret)

        ret = ameba.verify_images()
        if ret != ErrType.OK:
            sys_exit(logger, False, ret)

        if not ameba.is_all_ram:
            ret = ameba.post_verify_images()
            if ret != ErrType.OK:
                sys_exit(logger, False, ret)

        ret = ameba.verify_images_by_hash()
        if ret != ErrType.OK:
            logger.error("Verify image fail")
            sys_exit(logger, False, ret)
    elif read_wifimac:
        # read wifi mac
        ret = ameba.prepare(show_device_info=False)
        if ret != ErrType.OK:
            logger.error("Prepare for read wifi-mac fail")
            sys_exit(logger, False, ret)

        logger.info(f'WiFiMAC: {ameba.device_info.get_wifi_mac_text()}')
    elif flash_reg_op is not None:
        # Flash status registers: read, or write and read back. No reset, as for read-wifimac
        ret = ameba.prepare(show_device_info=False)
        if ret != ErrType.OK:
            logger.error("Prepare for flash status register access fail")
            sys_exit(logger, False, ret)

        kind, arg = flash_reg_op
        info = ameba.device_info
        logger.info(f"Flash: {'NAND' if info.is_boot_from_nand() else 'NOR'}, MID=0x{info.flash_mid:02X}, "
                    f"DID=0x{info.flash_did:04X}")
        if kind == "read":
            names = [n for n in arg if n in ameba.flash_sr_regs()]
            for n in arg:
                if n not in names:
                    logger.warning(f"{n} is not supported on {'NAND' if info.is_boot_from_nand() else 'NOR'} flash, skipped")
            ret, values = ameba.read_flash_regs(names)
            if ret != ErrType.OK:
                sys_exit(logger, False, ret)
            for n in names:
                logger.info(f"Flash SR: {ameba.describe_flash_reg(n, values[n])}")  # customized, do not modify
        else:
            ret = ameba.write_flash_regs(arg, force=flash_sr_force)
            if ret != ErrType.OK:
                logger.error("Write flash SR fail")
                sys_exit(logger, False, ret)
    elif (key_prog_specs is not None) or sec_en_bits:
        # Standalone OTP programming (no download in this invocation): key-prog
        # and/or the security enable bits.
        ret = ameba.prepare(show_device_info=False)
        if ret != ErrType.OK:
            logger.error("Prepare for OTP program fail")
            sys_exit(logger, False, ret)

        for idx, spec in enumerate(key_prog_specs or []):
            logger.info(f"Program key {idx + 1}/{len(key_prog_specs)} at {hex(spec['address'])}...")
            ret = ameba.burn_key(**spec)
            if ret != ErrType.OK:
                logger.error(f"Program key at {hex(spec['address'])} fail")
                sys_exit(logger, False, ret)

        for name, phy_bit in (sec_en_bits or []):
            ret = ameba.burn_security_enable_bit(name, phy_bit)
            if ret != ErrType.OK:
                sys_exit(logger, False, ret)
    else:
        # erase
        ameba.enable_auto_flash_type_detect()
        ameba = prepare_with_flash_size_check(ameba, "Erase")

        if chip_erase:
            # Chip erase is ignored by the flash while any block is protected,
            # so remove the protection first and restore it afterwards
            flash_status = FlashBPS()
            try:
                ret = ameba.check_and_process_flash_lock(flash_status)
                if ret != ErrType.OK:
                    logger.error("Chip erase fail")
                    exit_with_flash_lock_restored(flash_status, ret)

                ret = ameba.erase_flash_chip()
                if ret != ErrType.OK:
                    logger.error("Chip erase fail")
                    exit_with_flash_lock_restored(flash_status, ret)

                ret = ameba.restore_flash_lock(flash_status)
                if ret != ErrType.OK:
                    sys_exit(logger, False, ret)
            finally:
                # Exception raised in between
                ameba.restore_flash_lock(flash_status)
            sys_exit(logger, True, ret)

        ret = ameba.validate_config_for_erase()
        if ret != ErrType.OK:
            sys_exit(logger, False, ret)

        ret = ameba.post_validate_config_for_erase()
        if ret != ErrType.OK:
            sys_exit(logger, False, ret)

        flash_status = FlashBPS()
        try:
            if (not profile_info.is_ram_address(memory_info.start_address)):
                ret = ameba.check_and_process_flash_lock(flash_status)
                if ret != ErrType.OK:
                    logger.error("Erase fail")
                    exit_with_flash_lock_restored(flash_status, ret)

            ret = ameba.erase_flash()
            if ret != ErrType.OK:
                logger.error(f"Erase failed")
                exit_with_flash_lock_restored(flash_status, ret)

            ret = ameba.restore_flash_lock(flash_status)
            if ret != ErrType.OK:
                sys_exit(logger, False, ret)
        finally:
            # Exception raised in between
            ameba.restore_flash_lock(flash_status)

    ameba.clean_up()

    if cancel_event is not None and cancel_event.is_set():
        logger.warning("Flash operation cancelled")
        sys.exit(130)

    sys_exit(logger, True, ret)


def flash_thread_runner(result_holder, index, port_name, logger, entry_args,
                        watchdog=None, active_handlers=None, active_handlers_lock=None):
    """Run flash_process_entry in a worker thread and record its exit status.

    flash_process_entry signals its result by calling sys.exit() (via sys_exit()
    or initial_serial_port). A sys.exit() raised inside a thread only terminates
    that thread, so the main process must collect each thread's status here and
    propagate a non-zero exit code itself; otherwise a failed flash would still
    report success (exit 0) to the caller/CI."""
    try:
        flash_process_entry(*entry_args)
        result_holder[index] = 0
    except SystemExit as se:
        code = se.code
        if code is None:
            result_holder[index] = 0
        elif isinstance(code, int):
            result_holder[index] = code
        else:
            result_holder[index] = 1
    except Exception:
        logger.exception(f"[{port_name}] flash thread exception")
        result_holder[index] = 1
    finally:
        if active_handlers is not None:
            with active_handlers_lock:
                active_handlers.pop(str(port_name), None)
        if watchdog is not None:
            watchdog.finish(port_name)


def print_serial_ports(usb):
    # Same filter as the GUI Scan button and its USB Download checkbox: USB or UART ports
    port_type = port_scanner.PORT_TYPE_USB if usb else port_scanner.PORT_TYPE_UART
    ports = port_scanner.scan_serial_ports(port_type)
    if not ports:
        print(f"No {port_type} port found")
        return
    print(f"Found {len(ports)} {port_type} port(s):")
    for port in ports:
        print(f"  {port_scanner.format_port_label(port)}")


def main(argc, argv):
    parser = argparse.ArgumentParser(description=None)
    parser.add_argument('-d', '--download', action='store_true', help='download images')
    parser.add_argument('-f', '--profile', type=str, help='device profile')
    parser.add_argument('-p', '--port', nargs="+", help='serial port')
    parser.add_argument('-b', '--baudrate', type=int, help='serial port baud rate')
    parser.add_argument('-i', '--image', type=str, help='single image')
    parser.add_argument('-r', '--image-dir', type=str, help='image directory')
    parser.add_argument('-a', '--start-address', type=str, help='start address, hex')
    parser.add_argument('-n', '--end-address', type=str, help='end address, hex')
    parser.add_argument('-z', '--size', type=int, help='size in KB')
    parser.add_argument('-m', '--memory-type', choices=['nor', 'nand', 'ram'], default=None,
                        help="'ram' for a RAM download/erase, flash otherwise (default). The NOR/NAND "
                             "flash type is reported by the device; 'nor'/'nand' are kept for compatibility")
    parser.add_argument('-e', '--erase', action='store_true', help='erase flash')
    parser.add_argument('-v', '--version', action='version', version=f'%(prog)s {version_info.version}')

    parser.add_argument('--chip-erase', action='store_true', help='chip erase')
    parser.add_argument('--scan', action='store_true', help='scan and print serial ports of current PC, '
                             'UART ports by default, USB ports with --usb')
    parser.add_argument('--usb', action='store_true', help='used with --scan to list USB ports instead of UART ports')
    parser.add_argument('--log-level', default='info', help='log level')
    parser.add_argument('--log-file', type=str,
                        help='append the default log to the specified file when the process exits')
    parser.add_argument('--partition-table', help="layout info, list")
    parser.add_argument('--read-wifimac', action='store_true', help="read wifi mac")
    parser.add_argument('--verify', action='store_true',
                        help='verify the images in flash against the image files with the SHA-256 calculated by '
                             'the flashloader (CmdSetVersion >= 2.3), no download; the images are given as for -d')
    parser.add_argument('--combine', action='store_true', help='combine images according to profile layout')
    parser.add_argument('--padding', type=parse_padding_byte, metavar='BYTE',
                        help='hex byte used to fill layout gaps with --combine (default: FF)')
    parser.add_argument('--output', type=str,
                        help='output directory for combined image_all.bin (default: AmebaFlash root)')
    parser.add_argument('--key-prog', action='store_true',
                        help='program key into OTP via KEY_PROG command')
    parser.add_argument('--key-type', type=lambda x: int(x, 0),
                        help='OTP storage type: 0=physical eFuse, 1=logical eFuse')
    parser.add_argument('--key-lock', type=lambda x: int(x, 0),
                        help='lock policy: 0=Unlock (no lock), 1=NoAccess (write+read lock). '
                             'Add --key-lock-write-only to lock write only (NoWrite).')
    parser.add_argument('--key-lock-write-only', action='store_true',
                        help='modifier for --key-lock 1: lock write only (NoWrite), not read. '
                             'Requires --key-lock 1.')
    parser.add_argument('--key-addr', type=str,
                        help='OTP key target start address (hex)')
    parser.add_argument('--key-data', type=str,
                        help='key data as hex string (model-unique / 一型一密); '
                             'omit for device-unique / 一机一密 (device generates key with TRNG)')
    parser.add_argument('--key-raw-data', type=str,
                        help='verification plaintext as hex string (model-unique only); '
                             'auto-generated (os.urandom 16B) when not specified')
    parser.add_argument('--key-enc-data', type=str,
                        help='expected ciphertext as hex string (model-unique only); '
                             'auto-computed as AES-ECB(KeyData, RawData) when not specified')
    parser.add_argument('--rsip-en', action='store_true',
                        help='DANGER: permanently enable RSIP by clearing physical OTP 0x368[2]. '
                             'Irreversible. Runs after --key-prog in the same floader session, so a '
                             'device-unique key and its RSIP enable need no bootable firmware in between. '
                             'For the reversible development path use AT+SEC=RSIP_EN,temp instead.')
    parser.add_argument('--sboot-en', action='store_true',
                        help='DANGER: permanently enable secure boot by clearing physical OTP 0x368[3]. '
                             'Irreversible; the device will refuse unsigned firmware afterwards. '
                             'For the reversible development path use AT+SEC=SBOOT_EN,temp instead.')

    parser.add_argument('--read-flash-status', nargs='*', metavar='REG', type=str.upper,
                        choices=FLASH_SR_NAMES,
                        help='read the flash status registers: SR1 and SR2 by default, or the given ones '
                             '(SR1/SR2/SR3; NAND: SR1 = protection register, SR2 = feature register)')
    parser.add_argument('--write-flash-status', nargs='+', action='extend', metavar='REG=VALUE[/MASK]',
                        help='write the flash status registers in the given order, each read back and verified, '
                             'e.g. lock: --write-flash-status SR1=0x3C, unlock: --write-flash-status SR1=0x00/0x3C. '
                             'VALUE and MASK are hex, /MASK changes only the MASK bits. Written to the '
                             'non-volatile status bits, kept after power down')
    parser.add_argument('--force-flash-status', action='store_true',
                        help='with --write-flash-status: write even if it may break the quad read (SR2 QE), set '
                             'the one time LB bits or lock the status registers for good (SRP0 + SRP1)')

    parser.add_argument('--remote-server', type=str, help='remote serial server IP address')
    parser.add_argument('--remote-password', type=str, help='remote serial server validation password')
    parser.add_argument('--no-reset', action='store_true', help='do not reset after flashing finished')
    parser.add_argument('--handshake', type=str.lower, choices=RtSettings.HANDSHAKE_STATES, default=None,
                        help='device state tried first when entering download mode, to skip the timeouts of '
                             'the other ones: app (application), rom (empty flash), download (ROM download '
                             'mode) or floader. If it fails, all the states are probed in turn. For this run '
                             'only, Handshake in Settings.json by default (rom)')
    parser.add_argument('--watchdog-timeout', type=float, default=None, metavar='SECONDS',
                        help='override Settings.json WatchdogTimeoutInSeconds; 0 disables it')

    args = parser.parse_args()
    if args.scan:
        print_serial_ports(args.usb)
        sys.exit(0)

    download = args.download
    profile = args.profile
    image = args.image
    image_dir = args.image_dir
    chip_erase = args.chip_erase
    serial_ports = args.port
    serial_baudrate = args.baudrate
    log_level = args.log_level.upper()
    log_file = args.log_file
    erase = args.erase
    start_addr = args.start_address
    end_addr = args.end_address
    size = args.size
    mem_t = args.memory_type
    partition_table = decoder_partition_string(args.partition_table)
    read_wifimac = args.read_wifimac
    verify = args.verify
    combine = args.combine
    padding = args.padding if args.padding is not None else 0xFF
    output_binary = args.output
    key_prog = args.key_prog
    sec_en_bits = []
    if args.rsip_en:
        sec_en_bits.append(("RSIP", OtpRsipEnPhyBit))
    if args.sboot_en:
        sec_en_bits.append(("secure boot", OtpSbootEnPhyBit))

    # Flash status register operation: None, ("read", [REG]) or ("write", [(REG, value, mask)])
    flash_reg_op = None
    flash_reg_error = None
    if (args.read_flash_status is not None) and (args.write_flash_status is not None):
        flash_reg_error = "--read-flash-status and --write-flash-status cannot be used together"
    elif args.read_flash_status is not None:
        flash_reg_op = ("read", list(dict.fromkeys(args.read_flash_status)) or list(FLASH_SR_DEFAULT_READ))
    elif args.write_flash_status is not None:
        try:
            flash_reg_op = ("write", parse_flash_sr_writes("--write-flash-status", args.write_flash_status))
        except ValueError as err:
            flash_reg_error = str(err)
    if args.force_flash_status and (args.write_flash_status is None) and flash_reg_error is None:
        flash_reg_error = "--force-flash-status is only used with --write-flash-status"

    remote_server = args.remote_server
    remote_port = 58916
    remote_password = args.remote_password
    no_reset = args.no_reset
    watchdog_timeout_override = args.watchdog_timeout

    # Session type: RAM or flash. The NOR/NAND flash type is reported by the device, the
    # device profile does not tell it. '-m nor'/'-m nand' select a flash session as before;
    # '-m nand' also accepts the NAND physical addresses of the previous versions.
    memory_type = MemoryInfo.PARTITION_TYPE_RAM if mem_t == "ram" else MemoryInfo.PARTITION_TYPE_FLASH
    legacy_nand = (mem_t == "nand")
    # Any -m is the call of the previous versions: --partition-table holds the legacy floader
    # memory type (RAM/NOR/NAND/VENDOR = 0/1/2/3), see normalize_partition_table()
    legacy_partition_table = (mem_t is not None)

    try:
        log_f = create_default_log_file(serial_ports)
        logger = create_logger("main", log_level=log_level, file=log_f)
    except OSError as err:
        print(f"Create default log file failed: {err}", file=sys.stderr)
        sys.exit(1)

    global _crash_logger
    _crash_logger = logger
    register_crash_handlers(logger, log_f)

    if watchdog_timeout_override is not None and watchdog_timeout_override < 0:
        logger.error("--watchdog-timeout must be greater than or equal to 0")
        sys.exit(1)

    if flash_reg_error is not None:
        logger.error(flash_reg_error)
        sys.exit(1)

    if log_file is not None:
        try:
            output_log_file = prepare_output_log_file(log_file)
        except OSError as err:
            logger.error(f"Invalid --log-file: {err}")
            sys.exit(1)
        register_log_file_append(log_f, output_log_file)
        logger.info(f"Log file: {output_log_file}")

    logger.info(f"AmebaFlash Version: {version_info.version}")

    if remote_server:
        logger.info(f"Using remote serial server: {remote_server}:{remote_port}")

    if profile is None:
        logger.error('Invalid arguments, no device profile specified')
        parser.print_usage()
        sys.exit(1)

    if not os.path.exists(profile):
        logger.error("Device profile '" + profile + "' does not exist")
        sys.exit(1)
    logger.info(f'Device profile: {profile}')

    # Load the device profile early so the memory type can be derived from it.
    try:
        profile_json = JsonUtils.load_from_file(profile)
        if profile_json is None:
            logger.error(f"Fail to load device profile {profile}")
            sys.exit(1)
        # Check the version saved in the file: a profile older than 1.2.0 is converted on load
        ver = Version(profile_json.get("Version") or "1.0.0")
        profile_info = RtkDeviceProfile(**profile_json)
        # Compared as a tuple, or e.g. 2.0 would be rejected for minor 0 < 1
        if ver.to_tuple() >= MinSupportedDeviceProfileVersion and profile_info.device_id != 0:
            logger.info(f"Device profile {profile} loaded")
            if profile_info.upgraded:
                logger.info(f"Device profile {ver.__repr__()} converted to {profile_info.version}: "
                            f"NOR/NAND partitions to FLASH, NAND addresses based at "
                            f"0x{MemoryInfo.FLASH_BASE_ADDRESS:08X}")
        else:
            logger.error(f"Fail to load device profile {profile}, unsupported version {ver.__repr__()}")
            sys.exit(1)
    except Exception as err:
        logger.error(f"Load device profile {profile} exception: {err}")
        sys.exit(1)

    if combine:
        # Same operations as the exclusive_ops check below, which --combine does not reach
        if download or verify or erase or chip_erase or read_wifimac or key_prog or sec_en_bits or flash_reg_op:
            logger.error("--combine cannot be used with flash operations")
            sys.exit(1)
        if image_dir is None:
            logger.error("Invalid arguments, no image directory specified for combine")
            parser.print_usage()
            sys.exit(1)
        if not os.path.isdir(image_dir):
            logger.error(f"Image directory {image_dir} does not exist")
            sys.exit(1)
        logger.info(f"Image dir: {image_dir}")
        logger.info(f"Padding byte: 0x{padding:02X}")
        try:
            combine_profile_images.combine_profile_images(
                profile_info, image_dir, logger, output_dir=output_binary,
                padding_byte=padding)
        except Exception as err:
            logger.error(f"Combine images failed: {err}")
            sys.exit(1)
        sys.exit(0)

    # Load settings only for operations that access the device. Combining images
    # is self-contained and must not read or update Settings.json.
    setting_path = os.path.realpath(os.path.join(RtkUtils.get_executable_root_path(), setting_file))
    logger.info(f"Settings path: {setting_path}")
    # Only save the settings back when they were loaded: saving the defaults used after
    # a load failure would overwrite the whole file, the user settings would be lost
    settings_loaded = False
    try:
        if os.path.exists(setting_path):
            dt = JsonUtils.load_from_file(setting_path, need_decrypt=False)
            settings = RtSettings(**(dt or {}))
        else:
            logger.debug(f"{setting_file} not exists!")
            settings = RtSettings(**{})
        settings_loaded = True
    except Exception as err:
        logger.error(f"Load settings exception: {err}")
        logger.warning(f"Run with default settings, {setting_file} is kept unchanged")
        settings = RtSettings(**{})

    watchdog_timeout = (settings.watchdog_timeout_in_second
                        if watchdog_timeout_override is None
                        else watchdog_timeout_override)
    if watchdog_timeout < 0:
        logger.error("WatchdogTimeoutInSeconds must be greater than or equal to 0")
        sys.exit(1)

    # CLI arguments are runtime-only — do not load defaults from Settings.json
    # to avoid stale state from a previous GUI or CLI run leaking into this one.

    logger.info(f"Memory type: {'RAM' if memory_type == MemoryInfo.PARTITION_TYPE_RAM else 'flash (NOR/NAND reported by the device)'}")
    if mem_t in ("nor", "nand"):
        logger.info(f"Memory type argument '{mem_t}' only selects flash, the flash type is reported by the device")

    if serial_ports is None:
        logger.error('Invalid arguments, no serial port specified')
        parser.print_usage()
        sys.exit(1)
    logger.info(f'Serial port: {serial_ports}')

    if serial_baudrate is None:
        logger.error('Invalid arguments, no serial baudrate specified')
        parser.print_usage()
        sys.exit(1)
    logger.info(f'Baudrate: {serial_baudrate}')

    # key-prog may run standalone OR be combined with download (single floader
    # session: program key(s) then immediately do the encrypted download without
    # a board reset; the floader encrypts/verifies with the RAM copy of the key).
    # chip-erase may run standalone OR be combined with download (erase the whole
    # chip, then program in the same run — download_images() does the erase first).
    # --rsip-en / --sboot-en may run standalone OR follow key-prog/download in the
    # same floader session, which is what lets a device-unique key be programmed and
    # its feature enabled without a bootable firmware in between.
    exclusive_ops = [erase, chip_erase, read_wifimac, flash_reg_op, verify]
    if download and chip_erase:
        # Combined chip-erase + download: chip-erase is part of the download flow,
        # so don't count it as a separate exclusive operation.
        exclusive_ops = [erase, read_wifimac, flash_reg_op, verify]
    op_count = sum(1 for op in exclusive_ops if op) + (1 if (download or key_prog or sec_en_bits) else 0)
    if op_count != 1:
        logger.error("Exactly one of {download[+key-prog][+chip-erase][+rsip-en/sboot-en], verify, erase, chip-erase, "
                     "read-wifimac, read-flash-status, write-flash-status, key-prog[+rsip-en/sboot-en], "
                     "rsip-en/sboot-en} should be set")
        sys.exit(1)
    if flash_reg_op is not None and memory_type == MemoryInfo.PARTITION_TYPE_RAM:
        logger.error("Flash status registers are not accessible with -m ram")
        sys.exit(1)

    # key_prog_specs: list of dicts (XTS needs two keys: ECB + CTR slots).
    # --key-addr / --key-data accept comma-separated lists; key-type/key-lock
    # apply to all entries.  Empty key-data entry = device-unique (TRNG on device).
    key_prog_specs = None
    if key_prog:
        if args.key_type is None or args.key_lock is None or args.key_addr is None:
            logger.error("key-type, key-lock and key-addr are required for key-prog")
            sys.exit(1)

        # Translate --key-lock user value to floader lock bitmask.
        #   --key-lock 0                  → lock=0 (no lock)
        #   --key-lock 1                  → lock=3 (NOWRITE | NOREAD = NoAccess)
        #   --key-lock 1 --key-lock-write-only → lock=2 (NOWRITE only)
        _LOCK_NOREAD  = 0x01   # KEY_PROG_LOCK_NOREAD  in floader_intf.h
        _LOCK_NOWRITE = 0x02   # KEY_PROG_LOCK_NOWRITE in floader_intf.h
        if args.key_lock == 0:
            _resolved_lock = 0
        elif args.key_lock == 1:
            if getattr(args, 'key_lock_write_only', False):
                _resolved_lock = _LOCK_NOWRITE          # 2: write-only lock
            else:
                _resolved_lock = _LOCK_NOWRITE | _LOCK_NOREAD  # 3: full lock
        else:
            logger.error(f"--key-lock must be 0 or 1 (got {args.key_lock}).")
            sys.exit(1)
        args.key_lock = _resolved_lock

        def parse_hex_bytes(name, value):
            if value is None or value == "":
                return b""
            if len(value) % 2 != 0:
                logger.error(
                    f"{name} length error: got {len(value)} hex chars, "
                    f"must be even (2 hex chars per byte).")
                sys.exit(1)
            try:
                return bytes.fromhex(value)
            except ValueError as err:
                logger.error(f"{name} contains non-hex characters: {err}")
                sys.exit(1)

        addr_list = [a.strip() for a in args.key_addr.split(",") if a.strip()]
        data_list = (args.key_data.split(",") if args.key_data else [])
        raw_list  = (args.key_raw_data.split(",") if args.key_raw_data else [])
        enc_list  = (args.key_enc_data.split(",") if args.key_enc_data else [])

        key_prog_specs = []
        for i, addr_str in enumerate(addr_list):
            try:
                key_addr = int(addr_str, 16)
            except Exception as err:
                logger.error(f"key-addr '{addr_str}' is invalid: {err}")
                sys.exit(1)
            key_prog_specs.append({
                "key_type": args.key_type,
                "lock": args.key_lock,
                "address": key_addr,
                "key_data": parse_hex_bytes("key-data", data_list[i].strip() if i < len(data_list) else None),
                "raw_data": parse_hex_bytes("key-raw-data", raw_list[i].strip() if i < len(raw_list) else None),
                "enc_data": parse_hex_bytes("key-enc-data", enc_list[i].strip() if i < len(enc_list) else None),
            })

    def log_auto_flash_type_detect():
        if settings.auto_flash_type_detect and not Ameba.is_auto_flash_type_detect_supported(profile_info):
            logger.info(f"Auto flash type detect: not supported by {profile_info.device_name}, ignored")
        elif settings.auto_flash_type_detect and (memory_type != MemoryInfo.PARTITION_TYPE_FLASH):
            logger.info(f"Auto flash type detect: only needed for FLASH, ignored")
        else:
            logger.info(f"Auto flash type detect: {'enabled' if settings.auto_flash_type_detect else 'disabled'}")

    memory_info = None
    images_info = None
    if download or verify:
        # download, or verify the downloaded images: the same image arguments
        if download:
            logger.info(f"Boot guard burn: {'disabled' if settings.dis_boot_guard_burn else 'enabled'}")
            log_auto_flash_type_detect()
        if (image is None) and (image_dir is None) and (partition_table is None):
            logger.error('Invalid arguments, no image or image_dir input')
            parser.print_usage()
            sys.exit(1)

        if image is not None:
            download_img_info = ImageInfo()
            if not os.path.exists(image):
                logger.error(f"Image {image} does not exist")
                sys.exit(1)
            download_img_info.image_name = image
            download_img_info.description = os.path.basename(image)

            if start_addr is None:
                logger.error(f"Start address is required for single image {'download' if download else 'verify'}")
                sys.exit(1)

            try:
                start_address = normalize_flash_address(int(start_addr, 16), legacy_nand, logger, "Start address")
            except Exception as err:
                logger.error(f"Start address is invalid: {err}")
                sys.exit(1)
            download_img_info.start_address = start_address

            if end_addr is not None:
                try:
                    end_address = normalize_flash_address(int(end_addr, 16), legacy_nand, logger, "End address")
                except Exception as err:
                    logger.error(f"End address is invalid: {err}")
                    sys.exit(1)
            else:
                # NAND needs a block aligned end address with room for bad blocks: when the
                # device reports NAND, the end is extended to the covered layout partitions
                end_address = start_address + os.path.getsize(image)
                download_img_info.end_from_image_size = True

            download_img_info.end_address = end_address
            # Partition type of the session: '-m ram' is required for a RAM address, as before
            download_img_info.memory_type = memory_type
            download_img_info.mandatory = True
            # A single image may actually be a merged image (e.g. image_all.bin)
            # that spans several partitions of the device profile layout. When
            # enabled (SplitSingleImageByLayout in Settings.json's General section,
            # default on), the download handler splits it by layout and skips the
            # all-FF padding between/after partitions instead of programming it.
            download_img_info.split_by_layout = settings.split_single_image_by_layout
            logger.info(
                f"Split single image by layout: {download_img_info.split_by_layout}")
            images_info = [download_img_info]
        elif partition_table is not None:
            try:
                partition_images = normalize_partition_table(partition_table, legacy_partition_table, logger)
            except Exception as err:
                logger.error(f"Partition table is invalid: {err}")
                sys.exit(1)
            images_info = []
            for img_json in partition_images:
                if sys.platform == "win32":
                    img_p = convert_mingw_path_to_windows(img_json.image_name)
                    img_json.image_name = img_p
                img_json.description = os.path.basename(img_json.image_name)
                images_info.append(img_json)
        else:
            images_info = None
            if not os.path.exists(image_dir):
                logger.error(f"Image directory {image_dir} does not exist")
                sys.exit(1)

            logger.info(f'Image dir: {image_dir}')
        if images_info:
            logger.info(f'Image info:')
            for img_info in images_info:
                for key, value in img_info.__repr__().items():
                    if key == "ImageName":
                        key = "Image"
                    if key in ("StartAddress", "EndAddress"):
                        value = f"0x{value:08X}"
                    logger.info(f'> {key}: {value}')
    elif read_wifimac or flash_reg_op:
        # profile, port, baudrate, memory-type
        pass
    elif key_prog or sec_en_bits:
        # OTP-only run (key-prog and/or security enable bits): needs no image
        # layout or erase range.
        pass
    else:
        # erase
        log_auto_flash_type_detect()
        if all([chip_erase, erase]):
            logger.warning(f"Both chip erase and erase are enabled, do chip erase only")
        if not chip_erase:
            memory_info = MemoryInfo()
            if start_addr is None:
                logger.error(f"Start address is required for erase flash")
                sys.exit(1)

            try:
                start_address = normalize_flash_address(int(start_addr, 16), legacy_nand, logger, "Start address")
            except Exception as err:
                logger.error(f"Start address is invalid: {err}")
                sys.exit(1)
            memory_info.start_address = start_address
            # Partition type, converted to the floader memory type after QUERY
            memory_info.memory_type = memory_type

            # NOR erases by size, NAND by end address: the flash type is only known after
            # QUERY, so either one is accepted here and the other one derived from it
            if (end_addr is None) and (size is None):
                logger.error(f"Erase size or end address is required")
                sys.exit(1)
            # 0 would erase nothing yet report PASS, a negative size is sent wrapped around
            if (size is not None) and (size <= 0):
                logger.error(f"Erase size shall be greater than 0: {size}")
                sys.exit(1)

            if end_addr:
                try:
                    end_address = normalize_flash_address(int(end_addr, 16), legacy_nand, logger, "End address")
                except Exception as err:
                    logger.error(f"End address is invalid: {err}")
                    sys.exit(1)
            else:
                end_address = start_address + size * 1024

            if end_address <= start_address:
                logger.error(f"End address 0x{end_address:08X} should be greater than start address 0x{start_address:08X}")
                sys.exit(1)

            memory_info.end_address = end_address
            memory_info.size_in_kbyte = size if size is not None else divide_then_round_up(end_address - start_address, 1024)

    if (not read_wifimac) and (not verify) and (not key_prog) and (not sec_en_bits) and (not flash_reg_op):
        if chip_erase:
            logger.info(f"Chip erase: {chip_erase}")
            if memory_type == MemoryInfo.PARTITION_TYPE_RAM:
                # Chip erase is defined for flash only, never fall back to a NOR chip erase for RAM.
                # A RAM range is erased by --erase -m ram, which memsets it only when ProgramConfig1
                # bit4 is set (with the value of bits 23~16), otherwise it is skipped
                logger.error("Chip erase is not supported for RAM memory type")
                sys.exit(1)
        else:
            logger.info(f"Chip erase: False")

    try:
        # load settings
        setting_path = os.path.realpath(os.path.join(RtkUtils.get_executable_root_path(), setting_file))
        logger.info(f"Settings path: {setting_path}")

        # Save engine-level settings (timeouts, retry counts, DTR/RTS timing, etc.)
        # CLI arguments are runtime-only — do NOT overwrite profile, port, baudrate,
        # image, image_dir, address, chip_erase, or post_process in Settings.json
        # to avoid polluting GUI preferences with one-off CLI choices.
        if settings_loaded:
            try:
                JsonUtils.save_to_file(setting_path, settings.to_dict())
            except Exception as err:
                logger.debug(f"save {setting_file} exception: {err}")

        # --no-reset: override post_process at runtime without persisting to disk.
        # When not passed, post_process keeps whatever value is in Settings.json
        # (set by the GUI: NONE / RESET / INDICATION / BOOT).
        if no_reset:
            settings.post_process = "NONE"
        # --handshake: likewise for this run only, Settings.json keeps its Handshake
        if args.handshake is not None:
            settings.handshake = args.handshake
        logger.info(f"Handshake first: {settings.handshake}")

        threads_list = []
        cancel_event = threading.Event()
        active_handlers = {}
        active_handlers_lock = threading.Lock()
        # Default each port to failure (1); flash_thread_runner overwrites with the
        # real exit status so a thread that dies unexpectedly is still treated as a
        # failure for the process exit code.
        thread_results = [1] * len(serial_ports)
        watchdog = None
        if watchdog_timeout > 0:
            watchdog = FlashWatchdog(logger, serial_ports, watchdog_timeout)
            watchdog.start()
            logger.info(f"Flash watchdog inactivity timeout: {watchdog_timeout:g}s")

        for idx, sp in enumerate(serial_ports):
            entry_args = (
                profile_info, sp, serial_baudrate, image_dir, settings, deepcopy(images_info), chip_erase,
                memory_type, memory_info, download, log_level, log_f, read_wifimac,
                key_prog_specs, sec_en_bits, remote_server, remote_port, remote_password,
                cancel_event, active_handlers, active_handlers_lock, flash_reg_op, args.force_flash_status,
                verify)
            port_logger = logging.getLogger(str(sp))
            if watchdog is not None:
                watchdog.attach_logger(port_logger, sp)
            flash_thread = threading.Thread(
                target=flash_thread_runner,
                args=(thread_results, idx, sp, logger, entry_args, watchdog,
                      active_handlers, active_handlers_lock),
                name=f"flash-{sp}", daemon=True)
            threads_list.append(flash_thread)
            flash_thread.start()

        cancelled_by_user = False
        try:
            while any(thread.is_alive() for thread in threads_list):
                if _cancel_requested.is_set():
                    raise KeyboardInterrupt
                for thread in threads_list:
                    thread.join(timeout=0.1)
        except KeyboardInterrupt:
            cancelled_by_user = True
            _cancel_requested.set()
            cancel_event.set()
            logger.error("Cancellation requested by user")
            flush_logger(logger, sync=True)
            with active_handlers_lock:
                handlers = list(active_handlers.values())
            for handler in handlers:
                handler.cancel_io()
            cancel_deadline = time.monotonic() + 5.0
            while (any(thread.is_alive() for thread in threads_list)
                   and time.monotonic() < cancel_deadline):
                for thread in threads_list:
                    thread.join(timeout=0.1)
            alive_ports = [serial_ports[i] for i, thread in enumerate(threads_list)
                           if thread.is_alive()]
            if alive_ports:
                logger.error(
                    f"Flash thread(s) did not stop after cancellation: "
                    f"{', '.join(str(port) for port in alive_ports)}")
                logger.error("Force process exit after cancellation")
                flush_logger(logger, sync=True)
                close_crash_handlers()
                logging.shutdown()
                os._exit(130)
        finally:
            if watchdog is not None:
                watchdog.stop()

        if cancelled_by_user:
            logger.error("Flash operation cancelled by user")
            raise SystemExit(130)

        logger.info(f"All flash threads have completed")

        # Propagate a non-zero exit code if any port failed; a sys.exit() inside a
        # worker thread does not affect the main process on its own.
        failed_ports = [serial_ports[i] for i, code in enumerate(thread_results) if code != 0]
        if failed_ports:
            logger.error(f"Flash failed on port(s): {', '.join(str(p) for p in failed_ports)}")
            sys.exit(1)
        sys.exit(0)
    except Exception as err:
        logger.exception("Main process exception")
        sys_exit(logger, False, err)


def run_main():
    _cancel_requested.clear()
    previous_sigint_handler = signal.getsignal(signal.SIGINT)
    signal.signal(signal.SIGINT, _handle_interrupt_signal)
    try:
        main(len(sys.argv), sys.argv[1:])
    except SystemExit:
        raise
    except KeyboardInterrupt:
        if _crash_logger is not None:
            _crash_logger.error("Interrupted by user")
            flush_logger(_crash_logger, sync=True)
        else:
            print("Interrupted by user", file=sys.stderr)
        raise SystemExit(130)
    except BaseException:
        if _crash_logger is not None:
            _crash_logger.critical(
                "Unhandled exception in process entry", exc_info=True)
            flush_logger(_crash_logger, sync=True)
        else:
            sys.excepthook(*sys.exc_info())
        raise SystemExit(1)
    finally:
        signal.signal(signal.SIGINT, previous_sigint_handler)
        close_crash_handlers()


if __name__ == "__main__":
    run_main()

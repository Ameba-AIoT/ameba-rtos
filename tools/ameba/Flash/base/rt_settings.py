#! /usr/bin/env python
# -*- coding: utf-8 -*-

# Copyright (c) 2024 Realtek Semiconductor Corp.
# SPDX-License-Identifier: Apache-2.0


class RtSettings():
    MIN_ROM_BOOT_DELAY_IN_MILLISECOND = 50
    MIN_USB_ROM_BOOT_DELAY_IN_MILLISECOND = 200
    MIN_USB_FLOADER_BOOT_DELAY_IN_MILLISECOND = 200
    # Values of Handshake (--handshake): the device state tried first when entering download mode
    HANDSHAKE_STATES = ("app", "rom", "download", "floader")

    def __init__(self, **kwargs):
        # Settings.json is split into two sections:
        #   "General"     – RT / download-engine parameters (shared by CLI and GUI)
        #   "GUIRunTime" – GUI runtime selections (profile, port, image, etc.)
        # For backward compatibility with the old flat layout, any key missing
        # from its section falls back to the top-level kwargs.
        general = kwargs.get("General") or {}
        gui = kwargs.get("GUIRunTime") or {}

        def _c(key, default):
            return general[key] if key in general else kwargs.get(key, default)

        def _g(key, default):
            return gui[key] if key in gui else kwargs.get(key, default)

        # ── General: RT / download-engine fields ────────────────────────────
        self.sense_packet_count = _c("SensePacketCount", 32)
        self.request_retry_count = _c("RequestRetryCount", 3)
        self.request_retry_interval_second = round(_c("RequestRetryIntervalInMillisecond", 10) / 1000, 2)
        self.async_response_timeout_in_second = round(_c("AsyncResponseTimeoutInMillisecond", 1000) / 1000, 2)
        self.sync_response_timeout_in_second = round(_c("SyncResponseTimeoutInMillisecond", 1000) / 1000, 2)
        self.baudrate_switch_delay_in_second = round(_c("BaudrateSwitchDelayInMillisecond", 200) / 1000, 2)
        self.rom_boot_delay_in_second = round(max(_c("RomBootDelayInMillisecond", 100), self.MIN_ROM_BOOT_DELAY_IN_MILLISECOND) / 1000, 2)
        self.usb_rom_boot_delay_in_second = round(max(_c("UsbRomBootDelayInMillisecond", 1000), self.MIN_USB_ROM_BOOT_DELAY_IN_MILLISECOND) / 1000, 2)
        self.usb_floader_boot_delay_in_second = round(max(_c("UsbFloaderBootDelayInMillisecond", 1000), self.MIN_USB_FLOADER_BOOT_DELAY_IN_MILLISECOND) / 1000, 2)
        self.switch_baudrate_at_floader = _c("SwitchBaudrateAtFloader", 0)
        self.write_response_timeout_in_second = round(_c("WriteResponseTimeoutInMillisecond", 2000) / 1000, 2)
        self.floader_boot_delay_in_second = round(_c("FloaderBootDelayInMillisecond", 1000) / 1000, 2)
        self.auto_switch_to_download_mode_with_dtr_rts = _c("AutoSwitchToDownloadModeWithDtrRts", 1)
        self.auto_reset_device_with_dtr_rts = _c("AutoResetDeviceWithDtrRts", 1)
        self.auto_switch_to_download_mode_with_dtr_rts_first = _c("AutoSwitchToDownloadModeWithDtrRtsFirst", 0)
        self.erase_by_block = _c("EraseByBlock", 0)
        self.program_config1 = _c("ProgramConfig1", 0)
        self.program_config2 = _c("ProgramConfig2", 0)
        self.disable_nand_access_with_uart = _c("DisableNandAccessWithUart", 0)
        self.ram_download_padding_byte = _c("RamDownloadPaddingByte", 0x00)
        self.auto_program_spic_addr_mode_4byte = _c("AutoProgramSpicAddrMode4Byte", 1)
        self.auto_switch_to_download_mode_with_dtr_rts_file = _c("AutoSwitchToDownloadModeWithDtrRtsTimingFile", "Reburn.cfg")
        self.auto_reset_device_with_dtr_rts_file = _c("AutoResetDeviceWithDtrRtsTimingFile", "Reset.cfg")
        self.serial_initial_read_timeout_in_second = round(_c("SerialInitialReadTimeoutInMillisecond", 20) / 1000, 2)
        self.rom_check_alive_timeout_in_second = round(_c("RomCheckAliveTimeoutMilliSeconds", 200) / 1000, 2)
        # Time to keep retrying to enter download mode (ROM handshake -> ESC + reboot uartburn ->
        # floader SENSE, with the DTR/RTS timing on UART) after the first round fails, e.g. for a
        # JIG pressed down after the download is started. 0 (default): no retry, as before.
        self.enter_download_mode_retry_timeout_in_second = round(
            max(int(_c("EnterDownloadModeRetryTimeoutInMillisecond", 0)), 0) / 1000, 3)
        # Device state tried first when entering download mode, so that its handshake does not wait
        # for the timeouts of the other states: app (APP shell), rom (empty flash, ESC + reboot uartburn),
        # download (ROM download mode, NAK) or floader (SENSE). When it fails, all the states are
        # probed in the former order. rom by default: an empty flash on the production line.
        handshake = str(_c("Handshake", "rom")).lower()
        self.handshake = handshake if handshake in self.HANDSHAKE_STATES else "rom"
        self.watchdog_timeout_in_second = float(_c("WatchdogTimeoutInSeconds", 1200))

        # PostProcess is shared: CLI writes "NONE"/"RESET", GUI uses "NONE"/"INDICATION"/"RESET"/"BOOT"
        self.post_process = _c("PostProcess", "RESET")

        # Whether a single image (the "-i" case) that is actually a merged
        # image_all is split by the device profile layout so the all-FF padding
        # between/after partitions is skipped instead of programmed. Shared by
        # CLI and GUI.
        self.split_single_image_by_layout = bool(_c("SplitSingleImageByLayout", False))

        # Boot guard burn: program the first bytes of the image at the flash start address
        # (8B on NOR, the first block on NAND) last, after every other byte is written and
        # verified, so an interrupted download leaves the device unbootable. Enabled by default.
        self.dis_boot_guard_burn = bool(_c("DisBootGuardBurn", False))

        # Auto detect flash type: if the flash info of the first QUERY is invalid, ask the
        # flashloader to re-initialize SPIC with the other flash type (NOR <-> NAND) and, if
        # that one is valid, program it into the boot select of logical OTP before download.
        # Only ICs listed in boot_flash_type_config.py support it. Disabled by default.
        self.auto_flash_type_detect = bool(_c("AutoFlashTypeDetect", False))

        # ── GUIRunTime: download target / GUI runtime fields ───────────────
        self.profile = _g("Profile", "")
        self.port = _g("Port", [])
        self.baudrate = _g("Baudrate", 1500000)
        self.image = _g("Image", "")
        self.image_dir = _g("ImageDir", "")
        self.address = _g("Address", 0x08000000)
        self.length = _g("Length", 0)
        self.factory_mode = _g("FactoryMode", False)
        self.chip_erase = _g("ChipErase", False)
        self.usb_download = _g("UsbDownload", False)
        self.save_log = _g("SaveLog", True)
        self.log_level = _g("LogLevel", "info")
        self.gui_language_zh = _g("GuiLanguageZh", False)
        # Number of port rows the GUI sizes its startup height to show without scrolling.
        self.gui_visible_ports = int(_g("GuiVisiblePorts", 20))
        self.reorder_mode = int(_g("ReorderMode", _g("REORDERMODE", 0)))
        port_slot_map = _g("PortSlotMap", {})
        self.port_slot_map = dict(port_slot_map) if isinstance(port_slot_map, dict) else {}
        # Continuous (JIG) download: one Download click keeps downloading one
        # board per JIG press. The JIG state is read from CTS and RTS is driven
        # low once the press is debounced so the device boots into download mode.
        self.continuous_download = bool(_g("ContinuousDownload", False))
        # How long RTS is held low after the debounced JIG press before the download starts.
        self.jig_start_delay_in_second = round(max(0, int(_g("JigStartDelayInMillisecond", 500))) / 1000, 3)
        # How long CTS has to stay stable before a JIG press/release is accepted.
        self.jig_debounce_in_second = round(max(0, int(_g("JigDebounceInMillisecond", 100))) / 1000, 3)
        # Clear the previous result when the JIG is pressed instead of when it is
        # released (mirrors CMODECLRRES of the 1-N MP ImageTool).
        self.jig_clear_result_on_press = bool(_g("JigClearResultOnPress", False))

    def to_dict(self):
        return {
            # ── General: RT / download-engine fields ────────────────────────
            "General": {
                "SensePacketCount": self.sense_packet_count,
                "RequestRetryCount": self.request_retry_count,
                "RequestRetryIntervalInMillisecond": int(self.request_retry_interval_second * 1000),
                "AsyncResponseTimeoutInMillisecond": int(self.async_response_timeout_in_second * 1000),
                "SyncResponseTimeoutInMillisecond": int(self.sync_response_timeout_in_second * 1000),
                "BaudrateSwitchDelayInMillisecond": int(self.baudrate_switch_delay_in_second * 1000),
                "RomBootDelayInMillisecond": int(self.rom_boot_delay_in_second * 1000),
                "UsbRomBootDelayInMillisecond": int(self.usb_rom_boot_delay_in_second * 1000),
                "UsbFloaderBootDelayInMillisecond": int(self.usb_floader_boot_delay_in_second * 1000),
                "SerialInitialReadTimeoutInMillisecond": int(self.serial_initial_read_timeout_in_second * 1000),
                "SwitchBaudrateAtFloader": self.switch_baudrate_at_floader,
                "WriteResponseTimeoutInMillisecond": int(self.write_response_timeout_in_second * 1000),
                "FloaderBootDelayInMillisecond": int(self.floader_boot_delay_in_second * 1000),
                "RomCheckAliveTimeoutMilliSeconds": int(self.rom_check_alive_timeout_in_second * 1000),
                "EnterDownloadModeRetryTimeoutInMillisecond": int(round(self.enter_download_mode_retry_timeout_in_second * 1000)),
                "Handshake": self.handshake,
                "WatchdogTimeoutInSeconds": self.watchdog_timeout_in_second,
                "AutoSwitchToDownloadModeWithDtrRts": self.auto_switch_to_download_mode_with_dtr_rts,
                "AutoSwitchToDownloadModeWithDtrRtsFirst": self.auto_switch_to_download_mode_with_dtr_rts_first,
                "AutoResetDeviceWithDtrRts": self.auto_reset_device_with_dtr_rts,
                "EraseByBlock": self.erase_by_block,
                "ProgramConfig1": self.program_config1,
                "ProgramConfig2": self.program_config2,
                "DisableNandAccessWithUart": self.disable_nand_access_with_uart,
                "RamDownloadPaddingByte": self.ram_download_padding_byte,
                "AutoProgramSpicAddrMode4Byte": self.auto_program_spic_addr_mode_4byte,
                "AutoSwitchToDownloadModeWithDtrRtsTimingFile": self.auto_switch_to_download_mode_with_dtr_rts_file,
                "AutoResetDeviceWithDtrRtsTimingFile": self.auto_reset_device_with_dtr_rts_file,
                "PostProcess": self.post_process,
                "SplitSingleImageByLayout": self.split_single_image_by_layout,
                "DisBootGuardBurn": self.dis_boot_guard_burn,
                "AutoFlashTypeDetect": self.auto_flash_type_detect,
            },
            # ── GUIRunTime: download target / GUI runtime fields ───────────
            "GUIRunTime": {
                "Profile": self.profile,
                "Port": self.port,
                "Baudrate": self.baudrate,
                "Image": self.image,
                "ImageDir": self.image_dir,
                "Address": self.address,
                "Length": self.length,
                "FactoryMode": self.factory_mode,
                "ChipErase": self.chip_erase,
                "UsbDownload": self.usb_download,
                "SaveLog": self.save_log,
                "LogLevel": self.log_level,
                "GuiLanguageZh": self.gui_language_zh,
                "GuiVisiblePorts": self.gui_visible_ports,
                "ReorderMode": self.reorder_mode,
                "PortSlotMap": self.port_slot_map,
                "ContinuousDownload": self.continuous_download,
                "JigStartDelayInMillisecond": int(round(self.jig_start_delay_in_second * 1000)),
                "JigDebounceInMillisecond": int(round(self.jig_debounce_in_second * 1000)),
                "JigClearResultOnPress": self.jig_clear_result_on_press,
            },
        }

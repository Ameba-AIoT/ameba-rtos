# Example Description

In this application, Ameba is designed as a vendor-specific USB host as a design reference for users to design customized USB applications. The USB vendor-specific host can communicate with vendor-specific USB device as defined in `usbd_vendor` application.

Currently it is only for RD internal debug usage and not available as default.

After each attach the host runs a continuous transfer test: a BULK loopback test, an INTR loopback test and an ISOC OUT + IN test run in parallel until the device is detached or the app is stopped, and their statistics are printed periodically.

# HW Configuration

Some Ameba boards require hardware rework to support USB Host mode.
Populate the designated resistor footprint with a **0Ohm resistor** (or apply a solder bridge)
to enable VBUS power supply to the USB device.
Refer to the [EVB User Guide](https://aiot.realmcu.com/filelist?document_type=9) for details.

## Board Rework Reference

### RTL8730E

| Board Variant      | Resistor | Rework Action                                  |
|--------------------|----------|------------------------------------------------|
| RTL8730EA / QFN100 | R20      | Populate with 0Ohm resistor or solder bridge     |
| RTL8730EL / QFN144 | R166     | Populate with 0Ohm resistor, or use an OTG cable |

### RTL8721F

| Board Variant    | Resistor | Rework Action                              |
|------------------|----------|--------------------------------------------|
| RTL8721FC0-R00   | R52      | Populate with 0Ohm resistor                 |
| RTL8721FA0-3V0   | R52      | Populate with 0Ohm resistor                 |
| RTL8721FL0-2V0   | R2       | Populate with 0Ohm resistor *(pre-reworked by default)* |

# SW configuration

1. Default configuration

	The `prj.conf` of this example sets the options below by default, no menuconfig is needed to run it:
	```
	CONFIG USB --->
	[*] Enable USB
			USB Mode (Host)  --->
	[*] 	VENDOR
	```

2. Build

	```
	./ameba.py build -a usbh_vendor -p
	```
	`-p` (pristine) drops the previous configuration and applies the `prj.conf` of this example.

3. (Optional) Change the configuration

	Only needed when the default configuration does not fit:
	1. Build once with `-p` as in step 2, so that the configuration starts from `prj.conf`.
	2. Run `./ameba.py menuconfig` and change the options.
	3. Rebuild without `-p`: `./ameba.py build -a usbh_vendor`.

	To keep a change permanently, add its `CONFIG_XXX=y` lines to `prj.conf` instead and build with `-p`.

4. Download

	Flash the images to the board with any of the tools below:
	* VS Code extension: https://aiot.realmcu.com/en/latest/tools/vscode/index.html
	* Image Tool (Windows): https://aiot.realmcu.com/en/latest/tools/image_tool/index.html
	* Flash Tool (cross-platform): https://aiot.realmcu.com/en/latest/tools/flash/index.html
	* Web flash tool: https://aiot.realmcu.com/en/resource/web_flash_tool.html

5. Prepare the vendor device: build the `usbd_vendor` example for another Ameba board (`./ameba.py build -a usbd_vendor -p`), download it and reset that board. It starts automatically and loops back the BULK/INTR/ISOC data the host sends, no command is needed.

# Expect result

1. Reset the board, following log shall be printed on the LOGUART console, make sure there is no USB related error reported:
	```
	[VND-I] USBH VENDOR demo start
	```

2. Connect the vendor-specific USB device (another Ameba board running the `usbd_vendor` application, already powered up) to the USB port of the board with USB cable. The host waits for the device without a time limit. Once attached, the class must finish its setup within 10 s (`USBH_VENDOR_READY_TIMEOUT_MS`), otherwise that attach is not tested and `[VND-E] Wait ready timeout` is printed.

3. After enumeration the class opens the pipes and the continuous test starts. The BULK and INTR loopback tests each run in their own thread: one round sends a buffer filled with the round index (modulo 256), reads it back and compares every byte. The ISOC test re-arms one OUT + IN run of `USBH_VENDOR_ISOC_RUN_CNT` (100) service intervals each time both directions report done. Their lines may interleave:
	```
	[VND-I] ATTACH
	[VEN-I] BULK EP86 MPS 512 intv 0
	...
	[VND-I] SETUP
	[VND-I] BULK loopback start, size 512
	[VND-I] INTR loopback start, size 1024
	[VND-I] ISOC test start, cnt 100, size 1024
	[VND-I] BULK rnd 9120 ok 9120 fail 0 (sub 0 mis 0 to 0) 100.0%
	[VND-I] INTR rnd 4410 ok 4410 fail 0 (sub 0 mis 0 to 0) 100.0%
	[VND-I] ISOC rnd 198 ok 198 fail 0 (sub 0 mis 0 to 0) 100.0%
	...
	```
	The `[VEN-I] <type> EPxx MPS ...` lines list the opened pipes and depend on the device. With `USBH_VENDOR_DEBUG` set to `1` in `usbh_vendor.h`, the class also dumps the data of every ISOC run (`[VEN-I] ISOC OUT test finish 100/100:` and `[VEN-I] ISOC IN test finish 100/100:` followed by the buffer content), which floods the console at continuous rate.

	Statistics line, one per test type, counted from the attach:
	```
	[VND-I] <type> rnd <total> ok <ok> fail <fail> (sub <s> mis <m> to <t>) <rate>%
	```
	* `rnd`: finished rounds (ISOC: finished runs), `ok` + `fail` = `rnd`.
	* `sub`: rounds whose transfer was refused by the class API at submit, so nothing was sent, `mis`: rounds whose loopback data mismatched (BULK/INTR only), `to`: rounds whose TX or RX completion did not come within the timeout. `fail` = `sub` + `mis` + `to`.
	* `<rate>`: `ok` / `rnd` in 0.1 percent steps, truncated, so `100.0%` means no failed round at all.

	The lines are printed every 5 s (`USBH_VENDOR_STAT_PERIOD_MS`), and every 1 s (`USBH_VENDOR_STAT_ERR_PERIOD_MS`) as long as any test failed a round since the previous print. An error never stops the test: the round is counted as failed and the next one starts. Per test type, the first 3 (`USBH_VENDOR_ERR_LOG_MAX`) failed rounds since the previous print are also logged one by one, the others are only counted:
	```
	[VND-E] BULK mismatch @<round>: <n> bad
	[VND-E] INTR TX timeout @<round>
	[VND-E] BULK RX timeout @<round>
	[VND-E] ISOC TX start fail @<round>: <err>
	```
	A device without ISOC endpoints prints `[VND-E] ISOC test skip` once, after which the BULK/INTR tests and the statistics go on.

	The test PASSes when, for every type, `fail` stays 0 and the rate reads `100.0%` while `rnd` keeps growing, and no other `[VND-E]`/`[VEN-E]` log is reported. Other failure logs:
	```
	[VND-E] Wait ready timeout
	[VND-E] Create BULK thread fail
	[VND-E] Wait test done timeout
	```

4. Hotplug (`USBH_VENDOR_HOT_PLUG_TEST` 1 in `example_usbh_vendor.c`, default): unplug the device, the stack is torn down and re-initialized:
	```
	[VND-I] DETACH
	[VND-I] Free heap: 0x...
	[VND-I] Reinit done
	```
	Unplugging ends the continuous test: the test threads leave within one transfer timeout (2 s), the transfers cut short by the detach are not counted as errors, and the final statistics of that attach are printed (same line format as above), followed by `USBH VENDOR demo done`. Re-plugging the device prints `ATTACH` and `SETUP` again and starts a new continuous test with the counters reset. The `Free heap` value shall stay stable across cycles. If the stack cannot be rebuilt, `[VND-E] Reinit fail: <err>` and `[VND-E] Hotplug thread exit` are printed.

# Note

This example provides no AT command; it runs automatically after boot.

For other chips, refer to the AN for setup guide.

# Supported IC

RTL8730E
RTL8721F
RTL8735C

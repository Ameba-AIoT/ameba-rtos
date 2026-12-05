# Example Description

In this application, Ameba is designed as an USB CDC ACM host which can communicate with specific USB CDC ACM device as defined in `usbd_cdc_acm` application.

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
	[*] CDC ACM
	```

2. Build

	```
	./ameba.py build -a usbh_cdc_acm -p
	```
	`-p` (pristine) drops the previous configuration and applies the `prj.conf` of this example.

3. (Optional) Change the configuration

	Only needed when the default configuration does not fit:
	1. Build once with `-p` as in step 2, so that the configuration starts from `prj.conf`.
	2. Run `./ameba.py menuconfig` and change the options.
	3. Rebuild without `-p`: `./ameba.py build -a usbh_cdc_acm`.

	To keep a change permanently, add its `CONFIG_XXX=y` lines to `prj.conf` instead and build with `-p`.

4. Download

	Flash the images to the board with any of the tools below:
	* VS Code extension: https://aiot.realmcu.com/en/latest/tools/vscode/index.html
	* Image Tool (Windows): https://aiot.realmcu.com/en/latest/tools/image_tool/index.html
	* Flash Tool (cross-platform): https://aiot.realmcu.com/en/latest/tools/flash/index.html
	* Web flash tool: https://aiot.realmcu.com/en/resource/web_flash_tool.html

# Expect result

1. Prepare the peer device: build the `usbd_cdc_acm` example (`./ameba.py build -a usbd_cdc_acm -p`) and download it to another Ameba board. It echoes back every bulk OUT transfer, which the loopback test of this example relies on.

2. Reset the host board, following log shall be printed on the LOGUART console, make sure there is no USB related error reported:
	```
	[ACM-I] USBH CDC ACM demo start
	[ACM-I] INIT
	[ACM-I] Wait for device attach
	```

3. Connect the USB port of the peer board to the USB port of the host board with USB cable. Each enumerated device runs a long run until it is unplugged. One cycle opens the port as a PC terminal does (SET_LINE_CODING, a different baud rate per cycle, read back and compared, then DTR/RTS on), runs `USBH_CDC_ACM_ROUNDS_PER_OPEN` (10) rounds of `USBH_CDC_ACM_LOOPBACK_CNT` (100) bulk loopback transfers of 1024 bytes, each one checked against the numbered pattern sent (`USBH_CDC_ACM_CHECK_DATA`), closes the port (DTR/RTS off), and starts the next cycle after `USBH_CDC_ACM_REOPEN_DELAY_MS` (100 ms). If the test runs successfully, the console will show one line per cycle:
	```
	[ACM-I] ATTACH
	[ACM-I] SETUP
	[ACM-I] Long run start, 10 x 100 x 1024B per open
	[ACM-I] Cycle 1 PASS: pass 1000 fail 0, total pass 1000 fail 0, heap 0x<value>
	[ACM-I] Cycle 2 PASS: pass 1000 fail 0, total pass 2000 fail 0, heap 0x<value>
	...
	```
	A failed transfer is counted and the run goes on; after `USBH_CDC_ACM_MISS_MAX` (3) failures in a row the rest of the cycle is given up. A cycle reads `FAIL` if any open, close or transfer step failed, with the cause printed before it: `Open fail: <err>`, `Line coding <rate>, want <rate>`, `Close fail: <err>`, `TX fail: <err>`, `TX timeout`, `RX fail: <err>`, `RX timeout`, `Data err: ...`. After `USBH_CDC_ACM_REBUILD_FAIL_CYCLES` (3) cycles in a row without a single good transfer, `No data in 3 cycles, rebuild stack` is printed and the stack is rebuilt as on a replug, which enumerates the device again and starts a new run. The totals are kept across replugs. The `heap` value shall stay stable across cycles.

4. Hotplug check: the example tears down and re-inits the USB stack on every detach, so unplug and re-plug the cable, following log shall be printed for each cycle, followed by a new long run as in step 3:
	```
	[ACM-I] DETACH
	[ACM-I] DEINIT
	[ACM-I] Free heap: 0x<value>
	[ACM-I] INIT
	[ACM-I] Reinit done
	[ACM-I] ATTACH
	[ACM-I] SETUP
	```
	The `Free heap` value shall stay stable across cycles, a value that keeps dropping indicates a memory leak.

# Note

This example provides no AT command; it runs automatically after boot.

The interrupt IN (notify) test is disabled by default. To run it, enable `Notification support` under `CDC ACM` (`CONFIG_USBH_CDC_ACM_NOTIFY_MENU=y`) as described in step 3 of `SW configuration`; each port open then waits up to 2 s for the SERIAL_STATE the `usbd_cdc_acm` peer sends when DTR is set, and a missing one is reported as `Notify fail: <err>` and fails the cycle.

Set `USBH_CDC_ACM_TP_TEST` to `1` in `example_usbh_cdc_acm.c` for a throughput test: each cycle runs its 1000 transfers on a TX and an RX thread at once, without a data check, and prints `TP TX <n> KB/s (<cnt>), RX <n> KB/s (<cnt>)` before the cycle line. A cycle FAILs only on TX transfers that did not complete; RX counts what the peer echoed back, which is less than TX with the default `usbd_cdc_acm` peer, as it drops an OUT packet while its IN is still busy.

# Supported IC

RTL8730E
RTL8721F
RTL8735C

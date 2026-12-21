# RFCOMM Demo

> **Note:** Requires a SoC with BR/EDR support (`BT_HAS_BREDR`): **AmebaSmart (RTL8730E)** and **AmebaLite**. Tested on AmebaSmart.

---

## GCC menuconfig

#### Manual (TUI)

1. BT: `./ameba.py menuconfig` --> `CONFIG BT` --> `Enable BT` --> `BT Mode Selection (DUAL_MODE)` --> `BT Example Demo` --> `BT RFC`

2. WiFi: `./ameba.py menuconfig` --> `CONFIG WIFI` --> `Enable Wifi` (default `y`)

3. (Optional, KM4 single core) `./ameba.py menuconfig` --> `CONFIG WHC INTF` --> `WHC MODE` --> `SINGLE CORE`

#### CLI / MCP (menuconfig --set)

> **CLI:** `./ameba.py menuconfig --set SYMBOL=VALUE [...]`  
> **MCP (ameba-dev):** call `kconfig_set` tool with symbols below as `assignments` list

| # | Symbol | Value | Note |
|---|--------|-------|------|
| 1 | `CONFIG_BT_MENU` | `y` | |
| 2 | `CONFIG_BT_DUAL_MODE` | `y` | RFCOMM needs BR/EDR; AmebaSmart defaults to DUAL_MODE |
| 3 | `CONFIG_BT_EXAMPLE_DEMO_MENU` | `y` | |
| 4 | `CONFIG_BT_RFC_MENU` | `y` | Selects `BT_RFC`, `BT_PROFILE_RFC_SUPPORT`, `BT_PROFILE_SDP_SUPPORT` |
| 5 | `CONFIG_WLAN_MENU` | `y` | Default `y` |
| 6 | `CONFIG_WIFI_SINGLE_CORE_MENU` | `y` | Optional, KM4 single core only |

---

## Build

#### Manual

```bash
source env.sh
./ameba.py build
```

#### CLI

```bash
./ameba.py build -q
```

#### MCP (ameba-dev)

Use `build_firmware` tool; SoC must be selected beforehand via `set_target`.

> BT examples are built into the main firmware via Kconfig. Do **not** use `./ameba.py build -a example <dir>`.

---

## Flash

#### Manual / CLI

```bash
./ameba.py flash
```

#### MCP (ameba-dev)

Use `flash_firmware_tool`; SoC and image directory are resolved from `set_target`. After flashing, send `AT+RST` and wait for `START SCHEDULER` in the boot log.

> **Note:** After switching between single core and dual core (`WIFI_SINGLE_CORE_MENU` / `WHC_INTF_IPC_MENU`), if BT init asserts (e.g. `Assert Error! freertos:xxxx` after `Start upper stack`), chip-erase the whole flash (MCP: `full_erase_flash_tool`) and flash again.

---

## ATCMD Reference

1. enable  `AT+BTDEMO=rfc,1`

2. start inquiry  `AT+BRGAP=inquiry_start,<limited_inquiry>,<timeout>`

   > limited_inquiry: `0` general / `1` limited. Only numbers are accepted, `true`/`false` is parsed as invalid.
   >
   > timeout: inquiry duration in units of 1.28 s
   >
   > e.g. `AT+BRGAP=inquiry_start,0,10`

3. connect to the peer RFCOMM device  `AT+BTRFC=conn,<bd_addr>`

   > e.g. `AT+BTRFC=conn,00e04c80070b`

4. send data to the peer RFCOMM device  `AT+BTRFC=send_data,<bd_addr>,<server_channel>,<data_value>`

   > e.g. send `{0x01,0x02,0x03}` to `00:e0:4c:80:07:0b` on server channel `0x03`: `AT+BTRFC=send_data,00e04c80070b,0x03,010203`

5. give credits to the peer RFCOMM device  `AT+BTRFC=give_credits,<bd_addr>,<server_channel>,<credits>`

   > e.g. `AT+BTRFC=give_credits,00e04c80070b,0x03,10`

6. disconnect from the peer RFCOMM device  `AT+BTRFC=disconn,<bd_addr>`

   > e.g. `AT+BTRFC=disconn,00e04c80070b`

7. disable  `AT+BTDEMO=rfc,0`

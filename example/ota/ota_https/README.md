# Example Description

This example demonstrates secure image update using Over-the-Air (OTA) programming over HTTPS protocol via Wireless Network.

The Ameba board downloads `ota_all.bin` from the HTTPS download server (in `tools\DownloadServer(HTTP)`) automatically with SSL/TLS encryption.

# HW Configuration

```
+------------------+          +------------------+           +------------------+
|                  |          |                  |  WiFi/    |                  |
|  Ameba Board     |   WiFi   |   WiFi Router    |  Ethernet |        PC        |
|  (RTL8730E/...   |<-------->|   (Same LAN)     |<--------->|   (HTTPS Server) |
|   RTL8726E, etc) |          |                  |           |                  |
|                  |          |                  |           |                  |
+------------------+          +------------------+           +------------------+
```

**Connection Requirements:**
- Ameba board connects to WiFi router via WiFi
- PC connects to the same router via WiFi or Ethernet (both must be on the same LAN)
- WiFi SSID and password need to be configured in the board
- HTTPS server script should be executed on PC before board reset

**Security Features:**
- SSL/TLS encrypted connection for secure OTA updates
- Server certificate verification for authentication (Optional)

# SW Configuration

1. **Configure HTTPS Server Settings**

   Modify `PORT`, `HOST` and `RESOURCE` in `example_ota_https.c` based on your download server settings:
   ```C
   #define PORT   443
   static const char *HOST = "192.168.3.37";
   static const char *RESOURCE = "ota_all.bin";
   ```
   **Note:** Replace the IP address with your PC's actual IP address on the local network.

2. **Select Image Switch Strategy**

   Select the strategy in menuconfig (`./ameba.py menuconfig`):
   ```
   CONFIG OTA --->
      [*] OTA Image Switch Strategy
          Select Strategy --->
             (X) Version Number Based    (OTA_SWITCH_BY_VERSION, default)
             ( ) Valid Header Based      (OTA_SWITCH_BY_VALID_HEADER)
   ```
   Save and exit.

   If `OTA_SWITCH_BY_VERSION` is selected, the new image must have a higher version number than the current one, otherwise the board keeps booting the old image and the update has no visible effect. Refer to [Image Pattern and Version Number](https://aiot.realmcu.com/en/latest/rtos/ota/index.html#version-number) for how to upgrade the version number.

3. **Build and Flash**
   - Build by command `./ameba.py build -a ota_https`
   - Download images to board using Ameba Image Tool

4. **Setup HTTPS Server**
   - Copy `ota_all.bin` into `tools\DownloadServer(HTTP)` folder
   - Configure the server as HTTPS server according to `tools\DownloadServer(HTTP)\readme.txt`
   - Execute the server script
   - Keep the server running during the OTA process

5. **Start OTA Update**

   Reset the board to start the download

# Expected Result

After booting, an HTTPS download example thread will be started automatically. The board will:
1. Connect to the configured WiFi network using the provided SSID and password
2. Establish a secure SSL/TLS connection to the HTTPS server on the PC (must be running before board reset)
3. Download the `ota_all.bin` image from the server with encryption
4. Verify the downloaded image integrity
5. Automatically reset and boot from the new image after successful OTA

**Note:** The board will boot from the new image only if:
- The image switch strategy is set to `OTA_SWITCH_BY_VALID_HEADER` (switch based on valid header), or
- The new image version number is greater than the current image version number when the image switch strategy is set to `OTA_SWITCH_BY_VERSION` (switch based on version number)

**Success Indicators:**
- Serial console shows successful WiFi connection
- SSL/TLS handshake completed successfully
- HTTPS download progress is displayed
- "OTA SUCCESS" message appears after image update
- Board automatically reboots with the new image

# Notes

- The HTTPS server script and board must be on the same local area network
- Ensure the HTTPS server is running before resetting the board
- The board will automatically start downloading after booting if network and server are ready
- If the board fails to connect to the router automatically, use the AT command `AT+WLCONN=ssid,<ssid>,pw,<password>` to connect manually

**SSL/TLS Configuration:**
If you encounter SSL connection errors:
```c
#define MBEDTLS_ERR_SSL_BAD_INPUT_DATA        -0x7100
#define MBEDTLS_ERR_SSL_INVALID_RECORD        -0x7200
```

Increase `MBEDTLS_SSL_IN_CONTENT_LEN` in menuconfig:
```
CONFIG MbedTLS --->
   (16384) Maximum len of incoming fragments
```
Save and exit, then rebuild and test again.

# Supported IC

* RTL8730E
* RTL8726E
* RTL8720E
* RTL8713E
* RTL8710E
* RTL8721Dx
* RTL8721F
* RTL8720F
* RTL8735C

> **Before selecting pins**, refer to the [Peripheral Pin Usage Guide](../../../README.md).

# Example Description

1. This example describes how to use SPI read/write by MBED SPI API.
2. The SPI Interface provides a "Serial Peripheral Interface" Master.
3. This interface can be used for communication with SPI slave devices, such as FLASH memory, LCD screens and other modules or integrated circuits.
4. This example communicates data in interrupt mode.

# HW Configuration

In this example, it use 2 sets of SPI. One is master, the other is slave, by default it use SPI0 as slave, and use SPI1 as master. So we connect them as below:

- Connect `SPI0_MOSI` to `SPI1_MOSI`
- Connect `SPI0_MISO` to `SPI1_MISO`
- Connect `SPI0_SCLK `to `SPI1_SCLK`
- Connect `SPI0_CS `to `SPI1_CS`

For example:

- On RTL8730E, connect as below
  - Connect `SPI0_MOSI (_PA_13)` to `SPI1_MOSI (_PA_5)`
  - Connect `SPI0_MISO (_PA_14)` to `SPI1_MISO (_PA_4)`
  - Connect `SPI0_SCLK (_PA_15)` to `SPI1_SCLK (_PA_3)`
  - Connect `SPI0_CS   (_PA_16)` to `SPI1_CS (_PA_2)`
- On RTL8726E/RTL8720E/RTL8713E/RTL8710E, connect as below
  - Connect `SPI0_MOSI (_PA_29)` to `SPI1_MOSI (_PB_3)`
  - Connect `SPI0_MISO (_PA_30)` to `SPI1_MISO (_PB_4)`
  - Connect `SPI0_SCLK (_PA_28)` to `SPI1_SCLK (_PB_2)`
  - Connect `SPI0_CS   (_PA_31)` to `SPI1_CS   (_PB_5)`
- On RTL8721Dx, connect as below
  - Connect `SPI0_MOSI (_PB_24)` to `SPI1_MOSI (_PB_19)`
  - Connect `SPI0_MISO (_PB_25)` to `SPI1_MISO (_PB_20)`
  - Connect `SPI0_SCLK (_PB_23)` to `SPI1_SCLK (_PB_18)`
  - Connect `SPI0_CS (_PB_26)` to `SPI1_CS (_PB_21)`
- On RTL8721F, connect as below
  - Connect `SPI0_MOSI (_PA_30)` to `SPI1_MOSI (_PB_8)`
  - Connect `SPI0_MISO (_PA_31)` to `SPI1_MISO (_PB_9)`
  - Connect `SPI0_SCLK (_PA_29)` to `SPI1_SCLK (_PB_7)`
  - Connect `SPI0_CS (_PB_0)` to `SPI1_CS (_PB_10)`
- On RTL8720F, connect as below
  - Connect `SPI0_MOSI (_PA_8)` to `SPI1_MOSI (_PA_26)`
  - Connect `SPI0_MISO (_PA_9)` to `SPI1_MISO (_PA_27)`
  - Connect `SPI0_SCLK (_PA_7)` to `SPI1_SCLK (_PA_25)`
  - Connect `SPI0_CS (_PA_10)` to `SPI1_CS (_PA_28)`
- On RTL8735C, connect as below
  - Connect `SPI0_MOSI (_PE_8)` to `SPI1_MOSI (_PF_12)`
  - Connect `SPI0_MISO (_PE_7)` to `SPI1_MISO (_PF_11)`
  - Connect `SPI0_SCLK (_PE_6)` to `SPI1_SCLK (_PF_10)`
  - Connect `SPI0_CS (_PE_9)` to `SPI1_CS (_PF_13)`
  - On RTL8735C, SPI master and SPI slave are separate IPs, this example uses SPI0 master and SPI0 slave. `SPI1_XXX` are the pins of SPI0 master, and `SPI0_XXX` are the pins of SPI0 slave.

# SW configuration

- Build and Download:
   * Refer to the SDK Examples section of the online documentation to generate images.
   * `Download` images to board by Ameba Image Tool.
- By default, this example selecets two pinmux groups as MOSI/MISO/SCLK/CS, you can also modify pinmux group settings according to correct pinmux table.
- For example, if you want to modify pinmux group setting in RTL8730E, then you should refer to `UM0602_RTL8730E_pinmux.xls`.
- On RTL8735C, edit this line by hand in `example_mbed_spi_trx_interrupt.c` before building. The pins `_PF_10` ~ `_PF_13` belong to SPI0 master, but `MBED_SPI1` selects SPI1 master:

  ```c
  spi_master.spi_idx = MBED_SPI1;     // before
  spi_master.spi_idx = MBED_SPI0;     // after
  ```

# Expect result

1. After boot up, Master SPI and slave SPI communicate with each other, and exchanged data will be displayed and compared.
2. Master SPI Transmits data to slave SPI, and data transmitted by master and data received by slave will be displayed and compared.
3. When transmission finishes, the compared result will be notified as "Test result is ok" or "Test result is error".

# Note

1. Para spi_idx should be assigned first in the initialization process where SPI1(0x1)is for Master and SPI0(0x0) is for Slave. On RTL8735C, MBED_SPI0 is for both Master and Slave
2. Under DMA mode, both CPU and DMA have access to SPI buffer.
3. Start address of SPI buffer should be 32-Byte aligned and size of SPI buffer should be multiple of 32 Byte.

# Supported IC

RTL8730E
RTL8726E
RTL8720E
RTL8713E
RTL8710E
RTL8721Dx
RTL8721F
RTL8720F
RTL8735C

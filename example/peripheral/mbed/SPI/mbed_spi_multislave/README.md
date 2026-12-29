> **Before selecting pins**, refer to the [Peripheral Pin Usage Guide](../../../README.md).

# Example Description

1. This example shows master sends data to multiple slaves by MBED SPI API. The master uses **dual-task** mode: two independent worker threads share the SPI bus via a mutex, each owning one GPIO CS line (CS0 / CS1). This simulates an RTOS scenario where multiple tasks contend for a shared SPI bus, each addressing a different slave device.
2. The SPI Interface provides a "Serial Peripheral Interface" Master.
3. This interface can be used for communication with SPI slave devices, such as FLASH memory, LCD screens and other modules or integrated circuits.

# HW Configuration

- master's `MOSI` connect to slave1's `MOSI` & slave0's `MOSI`
- master's `MISO` connect to slave1's `MISO `& slave0's `MISO`
- master's `SCLK` connect to slave1's `SCLK` & slave0's `SCLK`
- master's `SPI_GPIO_CS0` connect to slave0's `CS`
- master's `SPI_GPIO_CS1` connect to slave1's `CS`

In this way, slave1 will be selected first as software configuration.

For example:

- On RTL8730E, connect as below

  - master's `MOSI (_PA_5)` connect to slave1's `MOSI (_PA_13)` & slave0's `MOSI (_PA_13)`
  - master's `MISO (_PA_4)` connect to slave1's `MISO (_PA_14)`& slave0's `MISO (_PA_14)`
  - master's `SCLK (_PA_3)` connect to slave1's `SCLK (_PA_15)` & slave0's `SCLK (_PA_15)`
  - master's `SPI_GPIO_CS0 (PA_0)` connect to slave0's `CS (_PA_16)`
  - master's `SPI_GPIO_CS1 (PA_1)` connect to slave1's `CS (_PA_16)`
- On RTL8726E/RTL8720E/RTL8713E/RTL8710E, connect as below

  - master's `MOSI (_PB_3)` connect to slave1's `MOSI (_PA_29)` & slave0's `MOSI (_PA_29)`
  - master's `MISO (_PB_4)` connect to slave1's `MISO (_PA_30)` & slave0's `MISO (_PA_30)`
  - master's `SCLK (_PB_2)` connect to slave1's `SCLK (_PA_28)`& slave0's `SCLK (_PA_28)`
  - master's `SPI_GPIO_CS0 (PA_0)` connect to slave0's `CS (_PA_31)`
  - master's `SPI_GPIO_CS1 (PA_1)` connect to slave1's `CS (_PA_31)`
- On RTL8721Dx, connect as below

  - master's `MOSI (_PB_19)` connect to slave1's `MOSI (_PB_24)`& slave0's `MOSI (_PB_24)`
  - master's `MISO (_PB_20)` connect to slave1's `MISO (_PB_25)`& slave0's `MISO (_PB_25)`
  - master's `SCLK (_PB_18)` connect to slave1's `SCLK (_PB_23)`& slave0's `SCLK (_PB_23)`
  - master's `SPI_GPIO_CS0 (_PB_30)` connect to slave0's `CS (_PB_26)`
  - master's `SPI_GPIO_CS1 (_PB_31)` connect to slave1's `CS (_PB_26)`
- On RTL8721F, connect as below

  - master's `MOSI (_PB_8)` connect to slave1's `MOSI (_PA_30)`& slave0's `MOSI (_PA_30)`
  - master's `MISO (_PB_9)` connect to slave1's `MISO (_PA_31)`& slave0's `MISO (_PA_31)`
  - master's `SCLK (_PB_7)` connect to slave1's `SCLK (_PA_29)`& slave0's `SCLK (_PA_29)`
  - master's `SPI_GPIO_CS0 (_PA_26)` connect to slave0's `CS (_PB_0)`
  - master's `SPI_GPIO_CS1 (_PA_25)` connect to slave1's `CS (_PB_0)`

- On RTL8720F, connect as below
  - master's `MOSI (_PA_26)` connect to slave1's `MOSI (_PA_8)` & slave0's `MOSI (_PA_8)`
  - master's `MISO (_PA_27)` connect to slave1's `MISO (_PA_9)`& slave0's `MISO (_PA_9)`
  - master's `SCLK (_PA_25)` connect to slave1's `SCLK (_PA_7)`& slave0's `SCLK (_PA_7)`
  - master's `SPI_GPIO_CS0 (_PA_10)` connect to slave0's `CS (_PA_10)`
  - master's `SPI_GPIO_CS1 (_PA_3)` connect to slave1's `CS (_PA_10)`

- On RTL8735C, connect as below
  - master's `MOSI (_PF_12)` connect to slave1's `MOSI (_PE_8)` & slave0's `MOSI (_PE_8)`
  - master's `MISO (_PF_11)` connect to slave1's `MISO (_PE_7)` & slave0's `MISO (_PE_7)`
  - master's `SCLK (_PF_10)` connect to slave1's `SCLK (_PE_6)` & slave0's `SCLK (_PE_6)`
  - master's `SPI_GPIO_CS0 (_PF_2)` connect to slave0's `CS (_PE_9)`
  - master's `SPI_GPIO_CS1 (_PF_3)` connect to slave1's `CS (_PE_9)`
  - master's `SPI_CS (_PF_13)` is the CS output of SPI hardware, leave it unconnected



# SW configuration

1. Build and Download:
   * Refer to the SDK Examples section of the online documentation to generate images.
   * `Download` images to board by Ameba Image Tool.
    - To build image for master device, `SPI_IS_AS_MASTER` need to be set 1
    - To build image for slave device, `SPI_IS_AS_MASTER` need to be set 0
    - On RTL8735C, to build image for master device, also edit this line by hand in `example_mbed_spi_multislave.c` before building. The pins `_PF_10` ~ `_PF_13` belong to SPI0 master, but `MBED_SPI1` selects SPI1 master:

      ```c
      spi_master.spi_idx = MBED_SPI1;     // before
      spi_master.spi_idx = MBED_SPI0;     // after
      ```

2. In this example, we use config SPI_IS_AS_MASTER to decide if device is master or slave.
   - If `SPI_IS_AS_MASTER` is 1, then device is master.
   - If `SPI_IS_AS_MASTER` is 0, then device is slave.
3. By default it use SPI0 as slave, and use SPI1 as master. On RTL8735C, SPI master and SPI slave are separate IPs, this example uses SPI0 master and SPI0 slave.
4. User can configure several slave selected lines of the master.

# Expect result

1. The master runs two worker threads sharing the SPI bus via a mutex, each with its own GPIO CS line (CS0/CS1). Each worker sends 10 rounds of data. Scheduling is non-deterministic.
2. The slave receives data from whichever worker holds the bus, auto-detects the pattern (increment for CS0, decrement for CS1), and verifies every byte. Summary shows `success`, `fail`, `deselected` counts.

# Note

1. Para spi_idx should be assigned first in the initialization process.
2. SPI1 is set as Master and SPI0 is set as Slave. On RTL8735C, SPI0 master and SPI0 slave are used instead.
3. Connect the master separately to slave1 and slave0 for the GND (ground) connection.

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

# 功能说明

本文档介绍 R-Mesh R-NAT 的角色自动选择（Autosel）与内网通讯（Intercom）功能，包括使用配置、应用开发和测试方法。

路由器能连接的设备数量有限。R-NAT 让一部分节点在连接路由器的同时开启 SoftAP，其它节点连到它下面上网，从而接入更多设备。

```text
                     路由器
                   /        \
             RNAT-A          RNAT-B          ← 直连路由器，同时开启 SoftAP(ssid和pw与路由器相同)
            /      \            |
      子节点 A1   子节点 A2   子节点 B1       ← 连接 RNAT，通过 RNAT 上网
                     |
                 子节点 A3                    ← 子节点下面还可以再接子节点
```

本版本新增两个功能，可以单独使用，也可以同时使用：

| 功能 | 作用 |
| --- | --- |
| **Autosel（角色自动选择）** | 节点自己决定做 RNAT 还是子节点，不需要逐个设定。所有节点可以使用同一份固件 |
| **Intercom（内网通讯）** | 不同 RNAT 下的节点可以直接互相通讯，不经过路由器。与路由器断开后，仍可互相通讯 |

# 硬件配置

- 开发板：RTL8721F，测试时至少 4 块。
- 路由器：
  - 子网掩码为 `255.255.255.0`，不使用 `10.200.x.x` 网段。
  - 所有节点要连接路由器的同一个频段。双频路由器请给两个频段设置不同的ssid。

# 软件配置

编译选项和运行参数需要**同时**设置。

## 编译选项

运行 `./ameba.py menuconfig`，打开以下选项：

| 菜单 | 选项 | 说明 |
| --- | --- | --- |
| CONFIG LWIP | Enable R-NAT（`CONFIG_RNAT_MENU`） | 必须打开 |
| CONFIG WIFI | Enable R-mesh（`CONFIG_RMESH_EN`） | 必须打开 |
| CONFIG WIFI | Enable R-NAT（`CONFIG_RNAT_EN`） | 必须打开 |
| CONFIG WIFI | Enable R-NAT auto selection（`CONFIG_RNAT_AUTOSEL_EN`） | 使用 Autosel 时打开 |
| CONFIG WIFI | Enable R-NAT intercom（`CONFIG_RNAT_INTERCOM_EN`） | 使用 Intercom 时打开 |
| CONFIG WIFI | SoftAP maximum station number（`CONFIG_WIFI_AP_STA_NUM`） | 每个 RNAT 最多带多少个子节点，默认 5，最大 25 |

## 运行参数

修改 `component/soc/usrcfg/amebagreen2/ameba_wificfg.c` 中的如下配置：

```c
wifi_user_config.wtn_en = 1;                 /* 打开 R-Mesh */
wifi_user_config.wtn_rnat_en = 1;            /* 打开 R-NAT，编译时打开了 Autosel 就自动选择角色 */
wifi_user_config.wtn_rnat_intercom_en = 1;   /* 打开 Intercom，不使用时设为 0 */
```

| 参数 | 默认值 | 说明 |
| --- | --- | --- |
| `wtn_en` | 0 | R-Mesh 总开关，必须为 1 |
| `wtn_rnat_en` | 0 | 1：打开 R-NAT。编译时打开了 Autosel，就自动选择角色（成为 RNAT 或子节点） |
| `wtn_rnat_intercom_en` | 0 | 1：打开 Intercom |
| `wtn_max_rnat_num` | 8 | 期望的 RNAT 数量，一般保持默认 |

所有节点的这些配置应保持一致。

# 应用开发

## 子节点

使用普通 socket 即可，不需要额外设置。

## RNAT

RNAT 有两个网络接口。它主动访问**其它 RNAT 或其它 RNAT 的子节点**时，socket 必须绑定到 SoftAP 接口：

```c
struct ifreq ifr = {0};

netif_index_to_name(netif_get_index(pnetif_ap), ifr.ifr_name);
setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &ifr, sizeof(ifr));
```

- 两个 RNAT 之间通讯时，两端都要绑定。
- 不要用 `bind()` 到 SoftAP IP 的方式代替，这样无法正常发送。
- 访问路由器或外网的 socket 不要绑定。

# 测试方法

按“软件配置”进行设置，所有开发板使用同一份固件。

## 常用命令

| 用途 | 命令 |
| --- | --- |
| 扫描网络，查看路由器的 MAC | `AT+WLSCAN` |
| 连接路由器 | `AT+WLCONN=ssid,<名称>,pw,<密码>` |
| 查看状态、IP 和子节点列表 | `AT+WLSTATE` |
| 子节点 ping | `AT+PING=<IP>` |
| RNAT ping 其它 RNAT 或其子节点 | `AT+PING=<IP>,if,1` |

## 判断节点角色

执行 `AT+WLSTATE`，查看 WLAN0 的 IP：

| WLAN0 的 IP | 角色 |
| --- | --- |
| 路由器网段，且 WLAN1 的 IP 是 `10.200.X.1` | RNAT |
| `10.200.X.x` | 子节点，`X` 对应它所在的 RNAT |
| 路由器网段，没有 WLAN1 | 正在等待选择角色，等待后再查看 |

## Autosel 测试

| 编号 | 步骤 | 预期结果 |
| --- | --- | --- |
| T1 | A 放在距离路由器较近的位置，上电并连接路由器 | A 成为 RNAT |
| T2 | B 放在离路由器较远、离 A 较近的位置，上电并连接路由器 | B 成为 A 的子节点，可以 ping 通路由器 |

如果 B 没有成为子节点，请让 B 离路由器更远、离 A 更近，然后重新连接。

## Intercom 测试

### 搭建拓扑

测试使用下面的拓扑：

```text
路由器 ─┬─ RNAT-A ── 子节点 A1
        └─ RNAT-B ── 子节点 B1
```

有两种搭建方式，根据测试目的选择：

| 方案 | 适用情况 | 能否验证 Autosel |
| --- | --- | --- |
| 一：按实际位置摆放 | 有足够的空间，希望接近真实使用场景 | 能，角色由节点自动选择 |
| 二：近距离指定连接 | 只在工位上测试 Intercom | 不能，连接关系由命令指定 |

### 方案一：按实际位置摆放

```text
子节点 A1 ──── RNAT-A ──── 路由器 ──── RNAT-B ──── 子节点 B1
```

1. A、B 放在路由器两侧，距离路由器较近，且 A 和 B 相互距离较远。
2. A1 放在靠近 A、离路由器较远的位置；B1 同样靠近 B 放置。
3. A、B 先上电，执行 `AT+WLCONN=ssid,<名称>,pw,<密码>`，确认都成为 RNAT。
4. A1、B1 再上电，执行同样的命令，确认 A1 成为 A 的子节点，B1 成为 B 的子节点。

如果 A1 或 B1 没有连到预期的 RNAT，请调整位置后重新连接。

### 方案二：近距离指定连接

所有板子都可以放在工位上，靠近路由器。

1. A、B 上电，执行 `AT+WLSCAN` 查看路由器的 MAC，然后指定连接路由器，确认都成为 RNAT：

   ```text
   AT+WLCONN=ssid,<名称>,bssid,<路由器的 MAC>,pw,<密码>
   ```

2. 在 A、B 上执行 `AT+WLSTATE`，记录 WLAN1 的 MAC。
3. A1、B1 上电，分别指定连接 A、B：

   ```text
   AT+WLCONN=ssid,<名称>,bssid,<A 或 B 的 WLAN1 MAC>,pw,<密码>
   ```

### 确认拓扑

两种方案都需要在每块板子上执行 `AT+WLSTATE` 确认：

- A、B 的 WLAN1 IP 为 `10.200.X.1`，下表中的 `<A>`、`<B>` 就是 A、B 各自的 `X`。
- A1 的 WLAN0 IP 为 `10.200.<A>.x`，B1 的 WLAN0 IP 为 `10.200.<B>.x`。

### 基本测试

| 编号 | 测试 | 命令（在发送方执行） |
| --- | --- | --- |
| I1 | A1 → B1 | `AT+PING=<B1 的 IP>` |
| I2 | A1 → RNAT-B | `AT+PING=10.200.<B>.1` |
| I3 | RNAT-A → RNAT-B | `AT+PING=10.200.<B>.1,if,1` |
| I4 | RNAT-A → B1 | `AT+PING=<B1 的 IP>,if,1` |
| I5 | A1 → 所有节点（广播） | `AT+PING=10.200.<A>.255` |

预期全部能 ping 通。

### 与路由器断开后的测试

| 编号 | 步骤 | 预期结果 |
| --- | --- | --- |
| I6 | 在 A 和 B 上执行 `AT+WLDISCONN` | A、B 与路由器断开，A1、B1 保持连接 |
| I7 | A1 ping B1 | 仍能 ping 通 |

# 注意事项

如需测试路由器真实断电，请先在 `ameba_wificfg.c` 中设置 `wifi_user_config.auto_reconnect_en = 0`。默认的auto reconnect会全信道扫描进行重连，对内网通讯有一定影响。

# 支持的芯片

RTL8721F

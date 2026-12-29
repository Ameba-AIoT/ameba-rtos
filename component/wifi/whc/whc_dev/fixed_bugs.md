# WHC device 已修复 bug / 决策记录

> 记录已解决的 bug 和非显然的决策。按 `<ref>` 立小节，和代码里的 `WHY(<ref>)` 对应。

## RSWLANDIOT-17770 — USB 双向 TCP 时 TX/RX 严重不均

- **代码**：`whc_dev/whc_dev_init.c` `whc_dev_init()`；`whc_dev/usb/whc_usb_dev.c` `whc_usb_dev_irq_task()`、`whc_usb_dev_rxbuf_config_cb()`；`driver/core/rtw_skbuff.c` `_dev_alloc_skb()` / `kfree_skb()`；
  `driver/core/rtw_ap.c` `rtw_ap_enqueue_for_sleeping_sta()`；amebagreen2 / amebadplus / RLE1509 的 `ameba_wificfg.c`。
- **症状**：未开 WHCH_TXAGG 时，单向 TX、RX 都正常，双向时 RX 几乎为 0。
- **根因**：TX 和 RX 共用一个 skb 池，TX 只要求池里剩 2 个就继续收 host 的包，RX 申请不到 skb 而丢包。
- **修法**：TX 和 RX 分池子，和 IPC、WHCH 一致。
  - TX 池 `SKB_POOL_DEV_TXDATA`，大小为 `skb_num_txdata` = bulk OUT 常驻的 skb + 6。用完时暂停收 host 的包，不丢包。
  - RX 池 `SKB_POOL_DEV_COMMON`，大小为 `skb_num_common`，管理帧和 device 自己发的包也用它。用完时丢掉新收的包。
  - 两个池子由 `init_skb_pool()` 登记到 `skb_pools[SKB_POOL_XXX]`，skb 的 `flag` 低 4 位是池子类型，`kfree_skb()` 据此还回原来的池子。
- **约束**：
  - **不要**把 TX 池并回 common 池，也**不要**只限 TX：RX 会反过来挤占 TX（实测 18:82）。
  - **不要**随意加大 RX 池：RX 完全不丢包时 AP 下行队列积压，TX 的 TCP ACK 变慢，比例会翻转。
  - `skb_num_txdata` 必须大于接口常驻的 rx buffer 数（USB 为 `WIFI_WHC_USB_BULKOUT_EP_NUM`），代码里没有检查，配小了 `whc_usb_dev_rxbuf_config_cb()` 会访问空指针。
  - `skb_num_txdata` 在 IPC 模式下是 host 分配的 skb 数，在 USB 模式下是 device TX 池的大小。没有用 TX 池的接口必须配 0，否则 `whc_dev_init()` 会多建一个没人用的池子。
  - USB **不再支持**共用池：旧的 usrcfg（没有配 `skb_num_txdata`）必须改成分池子的配置。
- **其他接口**：TX 池代码不依赖 USB，但目前只有 USB 用。SPDIO / SPI / UART 要用时：
  - 池子由 `whc_dev_init()` 在 `skb_num_txdata` 不为 0 时统一建好，接口 init 里不用再建。
  - 接收 host 包的 `dev_alloc_skb()`（包括 init 里的）都换成 `_dev_alloc_skb(SKB_POOL_DEV_TXDATA, length, reserve_len)`。
  - 去掉原来的 skb 剩余数门槛，申请返回 NULL 就暂停收 host 的包。
  - `ameba_wificfg.c` 里配 `skb_num_txdata`，`skb_num_common` 减掉 TX 用的部分。
- **验证**：RTL8721F 实测，`rx_ampdu_num` 为 8，TX 池 9，双向 TCP。单向 TX 41~44.8M、RX 37.2~50.8M。amebadplus 和 RLE1509 按同样的 RX 池 13 配置，没有实测。

  | skb_num_common | TX / RX (Mbps) | 比例 |
  |---|---|---|
  | 12 | 33.2 / 14.2（1 次） | 70:30 |
  | **13（采用）** 第一轮 | 16.6 / 35.2（3 次） | 32:68 |
  | **13（采用）** 第二轮 | 33.0 / 14.0（4 次） | 70:30 |
  | 14 | 12.4 / 41.3（1 次） | 23:77 |

- **已知限制**：RX 不再接近 0，但双向没有达到四六开，弱的一方约 12~18M。同一个 image 在不同时段会偏向不同方向，
  固定的池子大小控制不了比例，**不要**再靠调 `skb_num_common` 找平衡点。
  共用池加双向限额（TX 6，RX 8）也不达标（31.7 / 16.5），**不要**为此改回去。
  要做到四六开，需要按双向流量动态调整 RX 上限。

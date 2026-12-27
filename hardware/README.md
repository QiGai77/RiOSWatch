# RiOS Watch 硬件 · R33

46 mm 圆形四层主板 · 1.43 英寸 AMOLED · ESP32-S3 · 手焊优先。

| 工程 | 尺寸 | 层数 | ERC / DRC 错误 / 未连 / 图板差异 |
|---|---:|---:|---|
| [主板 R33](kicad/mainboard) | Ø46 mm | 4 | 0 / 0 / 0 / 0 |
| [心率板 R29](kicad/ppg) | 10 × 12 mm | 4 | 0 / 0 / 0 / 0 |
| [按压旋转表冠 R33](kicad/crown) | 6.8 × 8 mm | 2 | 0 / 0 / 0 / 0 |
| [GPS／北斗 G02](kicad/gnss) | 20 × 16 mm | 4 | 0 / 0 / 0 / 0 |

独立 KiCad 10.0.8 候选通过，合并后本机 KiCad 10.0.6 四板复跑（2026-12-27）：主板有 3 项原有库封装差异 warning（U2/U5/U7），其余三板无违规。未放宽 DRC 检查；0 错误不代表实物可生产。

**REVIEW-HOLD：所有工程与 Gerber 只供工程审阅，不批准下单、装配或通电。** 屏、电池、RF、整机装配和真机 BSP 尚未完成实物验收。

## 文件

- [KiCad 源工程](kicad)：每板只保存最新版本；R01 为稳定文件名，不是当前修订号。
- [BOM](bom)：型号、数量、购买链接、公开库存快照及待核项目；DNP 与裸测试点不购买。外部清单与子板 BOM 中相同线束/天线仅计一次。
- [Gerber](gerber)：原生 KiCad 导出铜层、阻焊、丝印、板框、PTH/NPTH 钻孔和 job 文件，仅当前 REVIEW-HOLD 版本。
- [软件与硬件引脚合同](../software/device/boards/rios_r31/README.md)：完整 29 GPIO、四板接口、DNP、功能模块、板级源文件指纹和编译安全门禁。实际 PCB 焊盘与固件常量由自动检查交叉验证。

![R33 主板正面](preview/mainboard-front.png)
![R33 主板背面](preview/mainboard-back.png)

主板为实际 KiCad 3D 预览；标准封装与 ESP32 官模，缺少确切 3D 文件的9个实体用标称/保守 Fab 包络表示（J1/J2、SW4/SW5、U2/U3/U4/U6/U7）；DNP 不渲染。冠、GNSS 为实际 PCB 图，PPG 保留 R29 预览。包络不是整机装配验证。

| 心率 R29 | 表冠 R33 | GNSS G02 |
|---|---|---|
| ![PPG](preview/ppg-front.png) | ![Crown](preview/crown-front.png) | ![GNSS](preview/gnss-front.png) |

## 这轮实际硬件修改

**电源**：依据 [TPS63070 Rev. B §8.4.5](https://www.ti.com/lit/ds/symlink/tps63070.pdf)，新增 R56 10kΩ 0603（[C25804](https://item.szlcsc.com/26547.html)），PS/SYNC 单独串阻，C8 右移0.35mm、C7保留位置、GND回流过孔靠近 C7；VSYS 独立背面旁路0.40mm，新增普通过孔一枚，总数254→255。按35µm铜/20µm孔镀铜/1.6mm板厚理论新增通路约8.06mΩ，1.5A 时压降12.1mV、耗散18.1mW；需确认实际板厂铜厚、瞬态载流、温升和回流。

**反馈电阻物料替换**：R17 由缺少明确公开库存的 C2692786 改为 [Vishay TNPW060376K8BEEA / C1870357](https://www.lcsc.com/product-detail/C1870357.html)，76.8kΩ ±0.1%、±25ppm/K，同0603焊盘，原理图和PCB的料号同步；[立创替代品快照](https://item.szlcsc.com/742315.html) 曾显示4705件、[DigiKey中国](https://www.digikey.cn/en/products/detail/vishay-dale/TNPW060376K8BEEA/1606982) 曾显示8848件，非实时锁库。[原厂规格书](https://www.vishay.com/docs/31006/tnpw.pdf)、[TPS63070](https://www.ti.com/lit/ds/symlink/tps63070.pdf)；R16/R17初始±0.1%、温漂分别±10/±25ppm/K、相对25℃温差保守65K、PFM反馈误差−1/+3%、反馈漏电±100nA，计算稳态约3.232～3.434V，标称3.300V；不包含瞬态、PCB寄生、温升和长期漂移。仅料号变更，铜层、孔、焊盘及DNP均未改。

**温控**：[BQ24072T Rev. C](https://www.ti.com/lit/ds/symlink/bq24072t.pdf) 当前 R52/R53=41.2kΩ、R54=100kΩ，103AT-2 10k NTC 近似曲线与器件公差计算冷截止5.6–9.2℃、热截止32.9–37.3℃；R7=2.94kΩ DNP，理论限流268–335mA，尚未放行。J2 1=BAT、2=NTC、3=GND。精确成品保护电池、NTC曲线/热耦合、充电峰值及故障切断待实测；不得拆电芯、焊电芯或绕过禁充。

另核对了可单买加10k/B3435 NTC的 [Liter 603030](https://liter-energy-battery.com/product/3-7v-500mah-603030/)（网站显示基础型号有货，最大充放电0.5C即250mA）与 [A&S 603030 原厂规格](https://www.szaspower.com/uploadfile/2025/06/05/20250605144934JWtQ5e.pdf)（520mAh、连续520mA、10k/B3435）；两者均不能按保护板过流阈值推定长期放电能力，不满足现方案高峰并发裕量，未替换电池。

**表冠**：J9/J1 逐针对应 1=E/按压→GPIO4、2=B→GPIO5、3=A→GPIO38、4=C/GND。旧R32线束不兼容；GPIO4为深睡 RTC EXT1 候选，GPIO39/40加减仅数字浅睡候选。按键的唤醒硬件与固件映射同步，真实唤醒尚未完成资格验证。

**GNSS**：旧E108-GN03D 20×22×7.8mm 与电池最坏包络30.5×32.5mm在Ø46mm内不可能同层摆放（任意旋转，中心距上界23.119mm，小于必要25.35mm）；旧直叠层粗估已18.75mm。改成 [E108-GN03 G02 载板](kicad/gnss/README.md)，9.7×10.5×2.4mm 模块、20×16×0.8mm 载板，保留主板 J6 四针、RX-only UART2 GPIO44；RF 天线分离，实际50Ω叠层与V_BCKP未接时要求、隔离及外壳空间仍待确认。模块 [立创 C42379193](https://item.szlcsc.com/44285134.html)，[国内现货快照](https://www.icdeal.com/product/117436642356778.html) 96件/¥27.1461（2026-12-27），未下单。

**紧凑 GPS 装配边界**：按整机有效内腔为完整 Ø46mm 圆的乐观假设（实际还要扣除壳壁、连接器和按键行程），电池最大30.5×32.5mm，矩形半边 a=15.25、b=16.25。对任意中心位移 d，最远角距离平方≥d²+a²+b²+2ad，故 d≤√(23²−b²)−a=1.027mm。20×16mm G02 的内切圆半径8mm，中心偏移≤15mm，两者中心距最大16.027mm，但不相交至少需15.25+8=23.25mm，任意旋转均不能同层容纳。即使缩掉载板，同层放置矩形短边的必要上限也仅为23+1.027−15.25=8.777mm，低于 E108-GN03 裸模组短边9.7mm。故现电池配Ø46mm不应继续盲目缩GNSS板，只能评估实际错层、改小电池或重新确认更大内腔；屏2.55 + 主板1.6 + 电池6.8 + G02基板0.8 + 模组2.4=14.15mm 是直叠名义厚度，尚未计壳体、主板器件、缓冲、线束、光学座及膨胀空间；不等同装配通过。不得通过压迫电芯解决干涉。

**屏幕原厂交叉核对（2026-12-27）**：[YTL JX943 C50396527](https://item.szlcsc.com/53021530.html) Rev1.0 第18页的主机24针与本板 J3 一致（1 RESET、2 GND、3 TE、4 CS、5 CLK、6 D1、7 D0、8 GND、9 IM1、10 MTP、11/12 VBAT、13/14 GND、15 VDD、16 TP_VDD、17 TP_INT、18 TP_RST、19 TP_SDA、20 TP_SCL、21 GND、22 D3、23 D2、24 VCI_EN）。[LCSC 单件出售页面](https://www.lcsc.com/product-image/C50396527.html) 的公开快照明确4件、起订1件、单件约USD14.15；未锁定库存或实发批次。第5页 VDDIO 1.7–1.95V、VCI 3.25–3.35V、ELVDD/ELVSS 为玻璃内部供电条件；第18页未提供主机 VDD、VBAT、VCI_EN、触摸电源的完整额定值/转换关系。第10页电源时序含 MIPI 标注，也未提供该模组 QSPI INIT 表，不能用裸芯片/其他模组数据代替。
- 对照[微雪1.43C原理图](https://files.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.43C/ESP32-S3-Touch-AMOLED-1.43C-Schematic.pdf)及[官方资料](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.43C/Resources-And-Documents)：成熟 CO5300/CST820 产品使用相似24针接口，但第10针 IM0 与 JX943 的 MTP 不同，且电压/驱动不同，禁止直接照搬。
- 找到可审阅的 [ST7801N ESP-IDF 驱动（Apache-2.0）](https://github.com/VIEWESMART/ESP32-S3-Round-Dev-Board/blob/5cff3a10df37a556a849b1f8a89d59912316ffa5/examples/esp-idf/ESP32-S3-Round-Dev-Board/viewe2.1/components/esp_lcd_st7801n/esp_lcd_st7801n.c)，其 QSPI 指令封装及复位逻辑可供后续 BSP 参考，但配套项目为410×502，且源文件明确厂商初始化表可能不同；不导入其 INIT 或假定 JX943 已验证。
- 原先 [Panox TR143R2404A](https://www.panoxdisplay.com/amoled/143oledtouch.html) 原厂现在给出[零售入口](https://www.aliexpress.com/item/1005013398929844.html)，但未核具体库存和发货版本；它使用 CO5300AF-08、不同24针，须重新核对连接器与供电，不是替换件。J3 隔离状态及软件引脚合同保持原样。

**GNSS 天线与装配约束**：[Molex 2065600050 应用规范](https://www.molex.com/content/dam/molex/molex-dot-com/products/automated/en-us/applicationspecificationspdf/206/206560/2065600050-AS.pdf) 对90×90mm参考地建议天线距平行地40mm、垂直地10mm、共面地5mm，同轴距辐射体至少5mm；其图表中平行地10mm效率约10%，明显不宜夹在电池、AMOLED和板间。[产品规格](https://www.molex.com/content/dam/molex/molex-dot-com/products/automated/en-us/productspecificationpdf/206/206560/2065600050-PS.pdf) 标明馈线处最大2mm，并非全体0.1mm薄膜。外壳非金属表耳/表带外延空间或其他经过小地板验证的天线才有机会；目前无合格整机RF布局。不可为了外观或薄度压缩电池安全余量。
**整机截面预算（源PCB实查）**：主板板心(30,30)mm，背面U1中心(30,25)，实际B.Fab包络相对板心[-9.05,9.05]×[-14.65,4.65]mm。电池中心最大偏移1.027mm距U1中心至多6.027mm，低于电池内切半径15.25mm，投影必重叠；[ESP32-S3-WROOM-1U Rev1.8 图10-2](https://documentation.espressif.com/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf) 模组高3.2±0.15mm，必须另留背部立高及隔离托架。J7前面包络[-14.95,-10.85]×[9.175,13.525]mm、J9前面[13.275,17.625]×[-3.05,3.05]mm均在中央屏投影内，[JST SH 原厂图](https://www.jst-mfg.com/product/pdf/eng/eSH.pdf) 侧插插合高度约2.95mm，不能假定整个正面平整。按2.55屏+2.95正面插合+1.6PCB+3.35背面模组+6.8电池+3.2GNSS直叠至少预算20.45mm；另需正面绝缘间隙、模组/电池隔板、软包膨胀余量（以电芯原厂许可为准）、外壳承力和PPG光学层等。按这些附加项暂计3.5～5.5mm，初步24～26mm厚作为装配研究目标而非完整CAD放行。后舱独立固定G02与心率板：以板心为原点，G02中心(0,-12)、外框20×16最大径向22.36mm；PPG中心(0,+5)、外框10×12最大径向12.08mm，两者净间隔3mm。此仅二维包络不含接插件、壳柱和插拔/线束，需独立托架固定，不能承压于电池；PPG贴肤窗口与光学隔墙、音频隔声/声腔仍须真实工程确认。
**电池候选复核**： [Honcell HCP703030NFC](https://www.honcell.com/Public/Uploads/uploadfile/files/20240322/DATASHEETHCP703030NFC3.7V650mAhPACK2024EDRE01.pdf) 成品三针/PCM/10k±1%B3435、650mAh、7.0×30.5×32.5mm，但最大持续650mA、未核散件现货；[Liter803030](https://liter-energy-battery.com/product/3-7v-700mah-803030/) 基础SKU库存快照30303，700mAh、0.5C=350mA，配置NTC不等同已装NTC版本现货；[LPHD7424037](https://li-polymer-battery.com/high-rate-3-7v-rechargeable-li-polymer-battery-lphd7424037-520mah-15c-with-pcm-jst-phr-2-connector/) 520mAh 15C 7.4×24×37mm，原厂裸电芯规格书与带PCM销售页需分开，不能把裸电芯7.8A直接当成保护成品保证，未核确切PCM电流、NTC B值与库存。两线成品+独立绝缘103AT-2贴靠是保留的工程方向，必须有电芯原厂允许的热耦合安装方式与脱落故障保护，不拆电芯、不焊极耳、不绕过PCM。现有R7/J2隔离不变。实际R33网表 U7 MAX98357 VDD直接VSYS，U8振动驱动及数字系统为3V3；[ESP32官方表6-4](https://documentation.espressif.com/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf) Wi-Fi峰值355mA@25℃/100%TX，[MAX98357原厂](https://www.analog.com/media/en/technical-documentation/data-sheets/max98357a-max98357b.pdf) 3.7V/8Ω条件下0.77W输出（1%THD+N）及不同电压/负载效率曲线。必须分别预算直供和转换功耗；不将保护过流阈值当连续能力。
   **供电预算验收情景（不是实测）**：针对低SOC的VSYS=3.0V，假设TPS63070转换效率85%，3V3设计峰值预留0.55～0.70A（含ESP32 TX 355mA、其余传感器/触摸/振动/逻辑为预算），转换输入0.712～0.906A；8Ω BTL直供3V理想满幅0.56W，以85%放大效率预算约0.22A；模组VBAT等直供预留0.15～0.30A，则合计约1.08～1.43A，乘1.2设计余量为1.30～1.71A。显示模组真实功耗、PCM电流、锂电低温/内阻、充放电路径及温升须另核。完整功能按连续≥1.7A、脉冲≥2A（厂商明确持续时间/温度条件）作为采购设计目标；若使用1.02A持续的VCELL必须先有可测峰值削减、故障保护及实测证明，不能按3.4A/<3秒代替持续能力。
**减薄可行性快速扫描**：实际 R33 KiCad 双面 footprint courtyard（缺少 courtyard 用实体包络，含DNP保留区）按0.2mm网格穷举主板半径22.5mm内、四周0.3mm间距、模块最大包络10.1×10.9mm/旋转90°以及12×12mm留区，正面和背面均无可用正交位置。若直接把GNSS裸模组集成主板以省掉后舱载板高度，须实质性重排布线和射频区域，不能简单塞进现布局。该扫描仅是 conservative 几何检查，不证明任意旋转均不可能，也不替代实际设计。
**G02 GNSS 实际修订**：保留20×16mm、四层0.8mm及J6线序；新增0402 C3隔直预留，实际 RF_IN 与 RF_ANT 分网（DNP时断开），J2右移0.65mm，局部过孔重布，16 vias。源KiCad10.0.8及本机10.0.6真实ERC/DRC error/未连/parity均0。推荐评估[Robusta SR4G031-100](https://www.antenova.com/robusta) 23×16×1.6mm反射型贴装天线，与原Molex平行金属限制不同，辐射面仍要求非导体净空及100mm同轴固定；国内库存未核。C3优先评估村田47pF GJM1555C1H470JB01D（[立创 C161322](https://item.szlcsc.com/172703.html)，国际站公开索引库存41880，非实时锁库）；原厂精确型号series S2P典型数据1559–1610MHz范围插损≤0.0076dB、回损≥41.4dB（25℃/0V/50Ω，非板级实测及非最坏工况）。保留DNP，禁止将RF断开状态当作GPS功能通过。具体购买链接、证据与限制见[G02文档](kicad/gnss/README.md)及[BOM](bom/gnss.csv)。
## 仍需解决的生产门槛

| 项目 | 放行条件 |
|---|---|
| JX943 1.43 AMOLED | 24针物理配对、针1、VDD/VBAT/VCI与触摸电压和完整INIT；原模块说明内电源定义有差异，J3及电源/触摸 DNP 保留 |
| 电池/电源 | 确定可采购保护成品电池和实际NTC；功率、绝缘及真实温升、充电截止与峰值 |
| 板厂与RF | 确定主板1.6mm、PPG/冠/GNSS 0.8mm实际叠层与公差，50Ω馈线、天线净空，两天线隔离，载流过孔与手焊装配 |
| 整机 | 电池禁止受压/碰焊点，冠+两键、喇叭/麦克风声腔、PPG光学窗、GNSS与电池/屏幕金属/手腕隔离，真实壳体模型与装配验证 |
| 软件 | 实际屏幕触摸、音频、IMU、心率、GPS、USB、睡眠及功耗在焊接后通过真机；当前只允许 compile-only 与模拟 |

ESP32 官模可从[历史提交](https://github.com/QiGai77/RiOS-Watch/blob/caf01a7e08072c35a074de189d57d172e4684740/hardware/R31/models/espressif.3dshapes/ESP32-S3-WROOM-1U.STEP)放入 `kicad/mainboard/models/espressif.3dshapes/`，避免在仓库堆积二进制模型。所有实体装配放行前保持原 DNP 隔离。

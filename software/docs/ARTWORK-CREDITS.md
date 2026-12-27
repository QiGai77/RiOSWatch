# 素材与归属

- Seed 是该项目原创的 ImageGen 生成角色；沿用用户选定的 Oriole Agent R11 视觉资产，并通过可复现的 `assets/generate_seed.py` 转换为 LVGL ARGB8888 数据。源 PNG、转换脚本与姿态数据均存放在 `assets/`。它不是第三方角色素材。
- 任务插画采用项目内固定矢量几何定义（`src/rio_task_icons.h`），不包含真实文件、账户内容或截图。界面截图应以当前项目的真实宿主渲染输出为准。
- 整体视觉承接 [Oriole](https://github.com/el/oriole) 的 Material 3 Expressive 方向；上游作者 Eliz，以及 Oriole 前身 HaloWatch 的 PopaSpinka，其许可署名保留于根目录 LICENSE。
- [LVGL](https://github.com/lvgl/lvgl) 是独立的 MIT 许可依赖；其完整许可包含在通过引导脚本取得的官方源码中。依赖所含字体和资源另循 LVGL 自带许可证/版权说明。
- 此处的视觉设计、交互布局与截图不声称获得任何其他品牌或软件产品的官方赞助、关联或授权。

## 字体

- 中文状态显示采用 Noto Sans SC 衍生的可重复转换字体（`assets/rio_font_cjk.c`、`assets/rio_font_cjk.h`、`assets/generate_cjk.py`），许可为 SIL Open Font License，见 [NotoSansSC-OFL.txt](../assets/NotoSansSC-OFL.txt)。它包含广泛的中文字符子集及 LVGL 内建后备字体，而非完整 Unicode 字库。
- 本地时钟大号数字字体及构建脚本的许可说明见 [rio_app_digits-OFL.txt](../assets/rio_app_digits-OFL.txt)。这些字体保留各自许可，不由本项目 MIT 覆盖。

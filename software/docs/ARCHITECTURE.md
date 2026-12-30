# RiOSWatch · 源码目录与维护边界

本阶段只整理源码位置和构建清单：原有 UI owner、业务行为、网关协议和硬件配置保持不变。腕端业务拆分与通信层改造在后续独立 PR 审查。

```text
software/
  gateway/       Python 网关与 Agent 协调
  src/
    app/         腕端应用状态与生命周期
    apps/        原生应用和 SVG source skin
    ui/          首页、任务、聊天等界面组件
    services/    文档、音乐、健康和小程序服务
    platform/    Host 专用入口
    app-sources.txt  Host 与 MCU 共用源码清单
  native/        Host 通信适配器
  device/        微雪 BSP、RTOS及历史实现
  include/       公开接口和共享协议
```

Host CMake 与 ESP32 target_manifest 共同验证 `src/app-sources.txt` 完整性，拒绝缺失、重复、陈旧路径，Host 入口不进入 MCU。历史 ESP32 示例移到 `device/legacy/`，迁移脚本移到文档 archive，不作为活动构建目标。

仅编译与宿主软件验证不等于实体板验收；微雪真机、功耗和长期稳定性仍需实测。

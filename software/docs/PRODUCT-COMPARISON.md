# RiOS · product reference comparison

Reference products are representative models, not claims of latest generation or
exhaustive third-party application support. Compare built-in use cases rather than
treating an absent feature in official documentation as proof of impossibility.

| Product | Main strength | Lessons for RiOS |
|---|---|---|
| [Apple Watch Series 11](https://support.apple.com/en-md/125093) | Siri, health, connectivity, polished ecosystem | accessibility, notification hierarchy, reliability |
| [Samsung Galaxy Watch8](https://www.samsung.com/us/watches/galaxy-watch8/) | Wear OS and Gemini cross-app assistant | natural voice, contextual controls, glanceable tasks |
| [HUAWEI WATCH GT 6](https://consumer.huawei.com/uk/wearables/watch-gt6/) | sport/health, GPS, calls, music | everyday battery and phone integration |
| [Garmin Venu 4](https://www.garmin.com/en-US/newsroom/press-release/sports-fitness/take-steps-towards-a-healthier-lifestyle-with-the-venu-4-from-garmin/) | sports/health analytics, GPS and music | robust sensor measurement, time-series records |
| [Oriole](https://github.com/el/oriole) | ESP32-S3 companion UI, Gemini, phone integration | direct reference for watch interaction, notification sync |
| [InfiniTime](https://github.com/InfiniTimeOrg/InfiniTime) | mature C++/FreeRTOS smartwatch firmware | predictable low-power operation, BLE, alarms, OTA |
| [Bangle.js 2](https://shop.espruino.com/banglejs2) / [apps](https://banglejs.com/apps/) | open app ecosystem and personal sensor data | extensible utilities and explicit device permissions |
| [LilyGO T-Watch S3](https://github.com/Xinyuan-LilyGO/documentation/blob/master/en/products/t-watch-series/t-watch-s3/index.md) | documented real board and drivers | reliable Board Support Package before custom PCB |
| RiOS | owner-authorized voice-to-workspace tasks, real document delivery and native page viewing | finish hardware and system integrations before claiming production readiness |

Priority: voice -> authorized AI task -> real execution -> verified artifact -> wrist
view, then phone notifications, connectivity recovery, alert hardware and power.
Don't confuse real software interfaces with physical product validation.

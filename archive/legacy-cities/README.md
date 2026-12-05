# 旧版示例城市归档

这些示例城市已不再随程序使用，数据保留在此处供回溯与旧格式验证。

| 路径 | 内容 |
| --- | --- |
| `cities/` | `city60`、`city96`、`city_demo`、`demo` 四个 cuc5 城市目录 |
| `legacy/` | 对应的旧格式 `.cuc4m` / `.cuc3l` 源文件 |
| `web-scenes/` | 浏览器只读模式曾使用的静态场景 JSON |
| `tools/make_city60.py` | `city60` 旧格式生成脚本，输出到 `legacy/city60.cuc4m` |

当前标准示例城市只保留 `data/cities/hetin-landu` 与城市包 `data/鹤汀兰都.cuc5`。
程序的城市库、浏览器目录和默认回退都已不再引用本目录。需要验证旧格式只读导入时，
可在桌面端手动选择 `legacy/` 下的文件。

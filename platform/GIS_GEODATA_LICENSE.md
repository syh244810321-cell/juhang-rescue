# 雁荡山示范区地名

`web-admin/src/utils/yandangPlaces.js` 是独立的 OSM 派生小型地名数据库，按 [ODbL 1.0](https://opendatacommons.org/licenses/odbl/1-0/) 提供。署名：© [OpenStreetMap contributors](https://www.openstreetmap.org/copyright)。派生数据库以可机读 JavaScript 数据形式保留；分发时保留数据和本说明。

2026-10-03 通过 OSM 官方 API 读取节点 7557777273、7557797148、8361465572、8562417143、8601262955、11264560408、12556031543、12556031546。每条记录保留原始 WGS84 坐标、名称及节点链接；只归类山峰、聚落、地标，不推断缺失地名、不复制私人联系信息、不把标签海拔当作实测 DEM。

覆盖只包含示范区附近这八个点，不是全国地名库。社区数据可能缺失或过时，正式救援需核对权威资料和实地信息。程序运行时不会向 OSM API / Overpass 查询真实任务范围。正式模式不默认载入示范地名。

其他任务区可在“地名”面板导入本地 GeoJSON（当前地图组件会话内使用，离开地图需重新导入，不上传服务器）。格式：RFC 7946 FeatureCollection；Point 坐标顺序 `[经度, 纬度]`，WGS84；`properties.name` 必填；来源填写顶层 `source` 或每个点的 `properties.source`；`kind` 可为 peak / settlement / landmark；`sourceUrl` 可选 HTTPS 来源。最多 2000 点、文件 1 MiB，不包含投影 `crs`。调用方需确保来源及使用授权。

正式部署可将同一格式的资料放到同源静态文件服务，设置 `VITE_GIS_PLACES_URL=/gis/places.geojson` 后重新构建。地图每次打开加载该固定地名库，切换任务区自动筛选；不发送范围参数、不允许第三方 URL 或 HTTP 重定向。此入口已实现，但本仓库没有全国地名库、区域包服务或自动下载全国 OSM 数据的流程。

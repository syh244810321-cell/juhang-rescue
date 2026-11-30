-- 将队友交接包的中文字段名转换为当前后端实体使用的英文字段名。
-- 只重命名字段，不删除或改写数据；适用于全新导入的 jyy 数据库。
SET NAMES utf8mb4;

ALTER TABLE `camera_capture_tasks`
  RENAME COLUMN `请求编号` TO `request_id`,
  RENAME COLUMN `摄像头编号` TO `camera_id`,
  RENAME COLUMN `创建时间` TO `created_at`,
  RENAME COLUMN `错误信息` TO `error`,
  RENAME COLUMN `事件编号` TO `event_id`,
  RENAME COLUMN `执行时间` TO `executed_at`,
  RENAME COLUMN `头盔编号` TO `helmet_id`,
  RENAME COLUMN `抓拍原因` TO `reason`,
  RENAME COLUMN `状态` TO `status`;

ALTER TABLE `camera_snapshots`
  RENAME COLUMN `字节数` TO `bytes`,
  RENAME COLUMN `摄像头编号` TO `camera_id`,
  RENAME COLUMN `拍摄时间` TO `captured_at`,
  RENAME COLUMN `内容类型` TO `content_type`,
  RENAME COLUMN `事件编号` TO `event_id`,
  RENAME COLUMN `头盔编号` TO `helmet_id`,
  RENAME COLUMN `媒体路径` TO `media_path`,
  RENAME COLUMN `接收时间` TO `received_at`,
  RENAME COLUMN `请求编号` TO `request_id`;

ALTER TABLE `device_commands`
  RENAME COLUMN `请求编号` TO `request_id`,
  RENAME COLUMN `指令内容` TO `command`,
  RENAME COLUMN `创建时间` TO `created_at`,
  RENAME COLUMN `设备编号` TO `device_id`,
  RENAME COLUMN `错误信息` TO `error`,
  RENAME COLUMN `执行时间` TO `executed_at`,
  RENAME COLUMN `状态` TO `status`;

ALTER TABLE `device_presence`
  RENAME COLUMN `设备编号` TO `device_id`,
  RENAME COLUMN `设备类型` TO `device_type`,
  RENAME COLUMN `最后在线时间` TO `last_seen_at`,
  RENAME COLUMN `状态` TO `status`;

ALTER TABLE `dispatch_tasks`
  RENAME COLUMN `确认时间` TO `acked_at`,
  RENAME COLUMN `指派设备` TO `assigned_device_id`,
  RENAME COLUMN `创建时间` TO `created_at`,
  RENAME COLUMN `投递状态` TO `delivery_status`,
  RENAME COLUMN `详情` TO `details`,
  RENAME COLUMN `错误信息` TO `error`,
  RENAME COLUMN `事件编号` TO `event_id`,
  RENAME COLUMN `优先级` TO `priority`,
  RENAME COLUMN `请求编号` TO `request_id`,
  RENAME COLUMN `发送时间` TO `sent_at`,
  RENAME COLUMN `状态` TO `status`,
  RENAME COLUMN `标题` TO `title`,
  RENAME COLUMN `更新时间` TO `updated_at`;

ALTER TABLE `geofences`
  RENAME COLUMN `启用` TO `active`,
  RENAME COLUMN `纬度` TO `latitude`,
  RENAME COLUMN `经度` TO `longitude`,
  RENAME COLUMN `名称` TO `name`,
  RENAME COLUMN `顶点JSON` TO `points_json`,
  RENAME COLUMN `半径米` TO `radius_meters`,
  RENAME COLUMN `形状类型` TO `shape_type`,
  RENAME COLUMN `类型` TO `type`,
  RENAME COLUMN `更新时间` TO `updated_at`;

ALTER TABLE `guidance_messages`
  RENAME COLUMN `内容` TO `content`,
  RENAME COLUMN `创建时间` TO `created_at`,
  RENAME COLUMN `投递状态` TO `delivery_status`,
  RENAME COLUMN `设备编号` TO `device_id`,
  RENAME COLUMN `发布时间` TO `published_at`;

ALTER TABLE `rescue_events`
  RENAME COLUMN `设备编号` TO `device_id`,
  RENAME COLUMN `外部事件编号` TO `external_event_id`,
  RENAME COLUMN `纬度` TO `latitude`,
  RENAME COLUMN `经度` TO `longitude`,
  RENAME COLUMN `发生时间` TO `occurred_at`,
  RENAME COLUMN `严重级别` TO `severity`,
  RENAME COLUMN `来源` TO `source`,
  RENAME COLUMN `状态` TO `status`,
  RENAME COLUMN `摘要` TO `summary`,
  RENAME COLUMN `类型` TO `type`,
  RENAME COLUMN `更新时间` TO `updated_at`;

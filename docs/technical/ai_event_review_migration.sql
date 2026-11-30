-- 视觉识别事件复核字段（MySQL 8；当前 backend 的 ddl-auto=update 也会自动补齐）
ALTER TABLE rescue_events ADD COLUMN IF NOT EXISTS detected_class VARCHAR(16) NULL;
ALTER TABLE rescue_events ADD COLUMN IF NOT EXISTS confidence DOUBLE NULL;
ALTER TABLE rescue_events ADD COLUMN IF NOT EXISTS snapshot_id VARCHAR(64) NULL;
ALTER TABLE rescue_events ADD COLUMN IF NOT EXISTS ai_review_decision VARCHAR(24) NULL;

-- 旧有 VISION 事件按待人工确认处理；非视觉事件保持 NULL。
UPDATE rescue_events SET ai_review_decision = 'PENDING'
WHERE type = 'VISION' AND (ai_review_decision IS NULL OR ai_review_decision = '');

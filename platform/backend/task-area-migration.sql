-- MySQL: apply only if rw.area_fence_id is absent. No rows are deleted or rewritten.
-- First inspect: SHOW COLUMNS FROM rw LIKE 'area_fence_id';
ALTER TABLE rw ADD COLUMN area_fence_id BIGINT NULL;

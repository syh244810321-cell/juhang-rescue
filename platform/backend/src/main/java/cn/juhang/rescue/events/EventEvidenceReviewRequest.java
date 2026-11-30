package cn.juhang.rescue.events;

import jakarta.validation.constraints.NotNull;

public record EventEvidenceReviewRequest(@NotNull EventEvidenceReviewStatus status, String reviewedClass, String note) { }

package cn.juhang.rescue.ai;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;

public record AiAnalyzeRequest(
        @NotBlank @Size(max = 32) String kind,
        @Size(max = 128) String subjectId,
        @Size(max = 280) String question,
        Long conversationId) { }

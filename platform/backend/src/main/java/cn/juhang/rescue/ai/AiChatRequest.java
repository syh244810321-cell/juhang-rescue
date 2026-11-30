package cn.juhang.rescue.ai;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.Size;
import java.util.Map;

public record AiChatRequest(@NotBlank @Size(max = 280) String question, Map<String, Object> context, Long conversationId) { }

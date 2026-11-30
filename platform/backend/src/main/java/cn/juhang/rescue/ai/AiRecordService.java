package cn.juhang.rescue.ai;

import com.fasterxml.jackson.core.type.TypeReference;
import com.fasterxml.jackson.databind.ObjectMapper;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import org.springframework.http.HttpStatus;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.web.server.ResponseStatusException;

@Service
public class AiRecordService {
    private final AiConversationRepository conversationRepository;
    private final AiMessageRepository messageRepository;
    private final ObjectMapper mapper;

    public AiRecordService(AiConversationRepository conversationRepository, AiMessageRepository messageRepository, ObjectMapper mapper) {
        this.conversationRepository = conversationRepository;
        this.messageRepository = messageRepository;
        this.mapper = mapper;
    }

    @Transactional
    public AiConversation resolve(String owner, Long requestedId, String title, String view, String subjectId) {
        if (requestedId != null) {
            return conversationRepository.findByIdAndOwnerUsername(requestedId, owner)
                    .orElseThrow(() -> new ResponseStatusException(HttpStatus.NOT_FOUND, "AI对话不存在或无权访问"));
        }
        return conversationRepository.save(new AiConversation(owner, clip(title, 120), clip(view, 32), clip(subjectId, 128)));
    }

    @Transactional(readOnly = true)
    public List<Map<String, Object>> list(String owner) {
        return conversationRepository.findTop50ByOwnerUsernameOrderByUpdatedAtDesc(owner).stream().map(item -> {
            Map<String, Object> value = new LinkedHashMap<>();
            value.put("id", item.getId()); value.put("title", item.getTitle()); value.put("view", item.getView());
            value.put("subjectId", item.getSubjectId()); value.put("createdAt", item.getCreatedAt());
            value.put("updatedAt", item.getUpdatedAt()); value.put("messageCount", messageRepository.countByConversationIdAndOwnerUsername(item.getId(), owner));
            return value;
        }).toList();
    }

    @Transactional(readOnly = true)
    public Map<String, Object> detail(String owner, Long id) {
        AiConversation conversation = owned(owner, id);
        Map<String, Object> value = new LinkedHashMap<>();
        value.put("id", conversation.getId()); value.put("title", conversation.getTitle()); value.put("view", conversation.getView());
        value.put("subjectId", conversation.getSubjectId()); value.put("createdAt", conversation.getCreatedAt()); value.put("updatedAt", conversation.getUpdatedAt());
        value.put("messages", messageRepository.findByConversationIdAndOwnerUsernameOrderByCreatedAtAsc(id, owner).stream().map(this::messageMap).toList());
        return value;
    }

    @Transactional
    public void delete(String owner, Long id) {
        owned(owner, id);
        messageRepository.deleteByConversationIdAndOwnerUsername(id, owner);
        conversationRepository.deleteById(id);
    }

    @Transactional(readOnly = true)
    public List<Map<String, String>> history(String owner, Long id, int limit) {
        if (id == null) return List.of();
        owned(owner, id);
        List<AiMessage> messages = messageRepository.findByConversationIdAndOwnerUsernameOrderByCreatedAtAsc(id, owner);
        List<AiMessage> chatMessages = messages.stream().filter(item -> "user".equals(item.getRole()) || "assistant".equals(item.getRole())).toList();
        int start = Math.max(0, chatMessages.size() - limit);
        List<Map<String, String>> result = new ArrayList<>();
        int totalChars = 0;
        for (int index = chatMessages.size() - 1; index >= start && totalChars < 9600; index--) {
            String content = redactForCloud(chatMessages.get(index).getContent());
            content = clip(content, Math.min(1200, Math.max(1, 9600 - totalChars)));
            result.add(0, Map.of("role", chatMessages.get(index).getRole(), "content", content));
            totalChars += content.length();
        }
        return result;
    }

    @Transactional
    public void saveChatTurn(AiConversation conversation, String question, String reply, boolean fallback) {
        String owner = conversation.getOwnerUsername();
        messageRepository.save(new AiMessage(conversation.getId(), owner, "user", clip(question, 280), null, null, false, null));
        messageRepository.save(new AiMessage(conversation.getId(), owner, "assistant", clip(reply, 4000), null, null, fallback, null));
        conversation.touch(); conversationRepository.save(conversation);
    }

    @Transactional
    public void saveAnalysis(AiConversation conversation, Map<String, Object> result) throws Exception {
        String owner = conversation.getOwnerUsername();
        String json = mapper.writeValueAsString(result);
        String summary = String.valueOf(result.getOrDefault("summary", "结构化分析结果"));
        messageRepository.save(new AiMessage(conversation.getId(), owner, "analysis", clip(summary, 4000), String.valueOf(result.getOrDefault("kind", "ANALYSIS")),
                result.get("subjectId") == null ? null : String.valueOf(result.get("subjectId")), Boolean.TRUE.equals(result.get("fallback")), json));
        conversation.touch(); conversationRepository.save(conversation);
    }

    private AiConversation owned(String owner, Long id) {
        return conversationRepository.findByIdAndOwnerUsername(id, owner)
                .orElseThrow(() -> new ResponseStatusException(HttpStatus.NOT_FOUND, "AI对话不存在或无权访问"));
    }

    private Map<String, Object> messageMap(AiMessage item) {
        Map<String, Object> value = new LinkedHashMap<>();
        value.put("id", item.getId()); value.put("role", item.getRole()); value.put("content", item.getContent()); value.put("kind", item.getKind());
        value.put("subjectId", item.getSubjectId()); value.put("createdAt", item.getCreatedAt()); value.put("fallback", item.isFallback());
        if (item.getAnalysisJson() != null && !item.getAnalysisJson().isBlank()) {
            try { value.put("analysis", mapper.readValue(item.getAnalysisJson(), new TypeReference<Map<String, Object>>() {})); } catch (Exception ignored) { }
        }
        return value;
    }

    private String clip(String value, int max) { if (value == null) return null; return value.length() > max ? value.substring(0, max) : value; }

    private String redactForCloud(String value) {
        if (value == null) return "";
        return value
                .replaceAll("(?i)(password|passwd|token|ssid|api[_ -]?key)\\s*[:=：]\\s*[^，,。；;\\s]+", "$1:已隐藏")
                .replaceAll("(密码|口令|令牌|密钥)\\s*[:：=]?\\s*[^，,。；;\\s]+", "$1：已隐藏");
    }
}

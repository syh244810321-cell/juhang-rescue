package cn.juhang.rescue.ai;

import cn.juhang.rescue.auth.WebLoginService;
import jakarta.servlet.http.HttpServletRequest;
import jakarta.validation.Valid;
import java.util.Map;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.CrossOrigin;
import org.springframework.web.bind.annotation.DeleteMapping;
import org.springframework.web.bind.annotation.GetMapping;
import org.springframework.web.bind.annotation.PathVariable;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RequestHeader;
import org.springframework.web.bind.annotation.RequestMapping;
import org.springframework.web.bind.annotation.RestController;
import org.springframework.web.server.ResponseStatusException;

@RestController
@CrossOrigin
@RequestMapping("/api/ai")
public class AiController {
    private final AiService service;
    private final AiRecordService records;
    private final WebLoginService loginService;
    public AiController(AiService service, AiRecordService records, WebLoginService loginService) { this.service = service; this.records = records; this.loginService = loginService; }

    @PostMapping("/chat")
    public Map<String, Object> chat(@Valid @RequestBody AiChatRequest request, @RequestHeader(name = "Authorization", required = false) String authorization) throws Exception {
        String owner = owner(authorization); return service.chat(request.question(), request.context(), authorization, request.conversationId(), owner);
    }

    @PostMapping("/analyze")
    public Map<String, Object> analyze(@Valid @RequestBody AiAnalyzeRequest request, @RequestHeader(name = "Authorization", required = false) String authorization) throws Exception {
        String owner = owner(authorization); return service.analyze(request, authorization, owner);
    }

    @GetMapping("/conversations")
    public Map<String, Object> conversations(@RequestHeader(name = "Authorization", required = false) String authorization) {
        return Map.of("items", records.list(owner(authorization)));
    }

    @GetMapping("/conversations/{id}")
    public Map<String, Object> conversation(@PathVariable Long id, @RequestHeader(name = "Authorization", required = false) String authorization) {
        return records.detail(owner(authorization), id);
    }

    @DeleteMapping("/conversations/{id}")
    public Map<String, Object> deleteConversation(@PathVariable Long id, @RequestHeader(name = "Authorization", required = false) String authorization) {
        records.delete(owner(authorization), id);
        return Map.of("deleted", true);
    }

    private String owner(String authorization) {
        String username = loginService.usernameFor(authorization);
        if (username == null) throw new ResponseStatusException(HttpStatus.UNAUTHORIZED, "登录会话已失效，请重新登录。");
        return username;
    }
}

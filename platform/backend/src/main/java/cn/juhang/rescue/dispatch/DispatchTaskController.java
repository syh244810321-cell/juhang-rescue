package cn.juhang.rescue.dispatch;
import cn.juhang.rescue.auth.WebLoginService;
import jakarta.validation.Valid;
import java.util.List;
import org.springframework.http.HttpStatus;
import org.springframework.web.bind.annotation.*;
@RestController @CrossOrigin @RequestMapping("/api/dispatches") public class DispatchTaskController {
 private final DispatchTaskService service; private final WebLoginService loginService; private final FieldFeedbackService feedbackService;
 public DispatchTaskController(DispatchTaskService service, WebLoginService loginService, FieldFeedbackService feedbackService){this.service=service;this.loginService=loginService;this.feedbackService=feedbackService;}
 @GetMapping public List<DispatchTask> list(){return service.list();}
 @PostMapping @ResponseStatus(HttpStatus.CREATED) public DispatchTask create(@RequestHeader(name="Authorization",required=false) String authorization,@Valid @RequestBody DispatchTaskRequest r){return service.create(r,actor(authorization));}
 @PatchMapping("/{id}/status") public DispatchTask status(@RequestHeader(name="Authorization",required=false) String authorization,@PathVariable Long id,@Valid @RequestBody DispatchStatusRequest r){return service.status(id,r,actor(authorization));}
 @PostMapping("/{id}/retry") public DispatchTask retry(@RequestHeader(name="Authorization",required=false) String authorization,@PathVariable Long id){return service.retry(id,actor(authorization));}
 @PostMapping("/{id}/feedback") public DispatchTask feedback(@RequestHeader(name="Authorization",required=false) String authorization,@PathVariable Long id,@Valid @RequestBody FieldFeedbackRequest request){
   if (!loginService.isValid(authorization)) throw new org.springframework.web.server.ResponseStatusException(HttpStatus.UNAUTHORIZED,"登录会话已过期");
   return feedbackService.feedback(id,request.status(),request.note(),loginService.usernameFor(authorization),loginService.roleFor(authorization));
 }
 public record FieldFeedbackRequest(@jakarta.validation.constraints.NotBlank String status,@jakarta.validation.constraints.NotBlank @jakarta.validation.constraints.Size(max=500) String note){}
 @ExceptionHandler(DispatchTaskService.NotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) void notFound(){}
 @ExceptionHandler(DispatchTaskService.EventNotFoundException.class) @ResponseStatus(HttpStatus.NOT_FOUND) java.util.Map<String,String> eventNotFound(){return java.util.Map.of("message","关联事件不存在。");}
 @ExceptionHandler({DispatchTaskService.EventClosedException.class,DispatchTaskService.EventNotReadyException.class,DispatchTaskService.RetryNotAvailableException.class,InvalidDispatchTransitionException.class})
 @ResponseStatus(HttpStatus.CONFLICT) java.util.Map<String,String> conflict(RuntimeException ex){return java.util.Map.of("message",ex instanceof DispatchTaskService.EventClosedException?"事件已结束，不能再创建调度任务。":ex instanceof DispatchTaskService.EventNotReadyException?"请先确认事件，再创建调度任务。":ex instanceof DispatchTaskService.RetryNotAvailableException?"当前调度任务不需要重试。":ex.getMessage());}
 private String actor(String authorization){String username=loginService.usernameFor(authorization);return username==null?"SYSTEM":username;}
}

package cn.juhang.rescue.guidance;
import cn.juhang.rescue.audit.AuditLogService;
import cn.juhang.rescue.control.CommandService;
import cn.juhang.rescue.control.ControlRequest;
import cn.juhang.rescue.events.EventTimelineService;
import cn.juhang.rescue.events.RescueEventRepository;
import cn.juhang.rescue.events.SosEventService;
import cn.juhang.rescue.voice.VoiceService;
import java.util.List;
import java.util.Map;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service public class GuidanceService {
  private static final Logger log = LoggerFactory.getLogger(GuidanceService.class);
  private final GuidanceMessageRepository repository;
  private final CommandService commandService;
  private final VoiceService voiceService;
  private final EventTimelineService timelineService;
  private final RescueEventRepository eventRepository;
  private final AuditLogService auditLogService;

  public GuidanceService(GuidanceMessageRepository repository,
                         CommandService commandService,
                         VoiceService voiceService,
                         EventTimelineService timelineService,
                         RescueEventRepository eventRepository,
                         AuditLogService auditLogService) {
    this.repository = repository;
    this.commandService = commandService;
    this.voiceService = voiceService;
    this.timelineService = timelineService;
    this.eventRepository = eventRepository;
    this.auditLogService = auditLogService;
  }

  @Transactional public GuidanceMessage send(GuidanceRequest r) { return send(r, "SYSTEM"); }

  @Transactional public GuidanceMessage send(GuidanceRequest r, String actor) {
    if (r.eventId() != null && !eventRepository.existsById(r.eventId())) throw new SosEventService.EventNotFoundException();
    GuidanceMessage message = repository.save(new GuidanceMessage(r));

    // 直接把“指导文本”下发给设备：固件每 3s 轮询 /api/commands/pending/{deviceId}，
    // 收到 PLAY_AUDIO <文本> 后用 tts_speak() 走与“询问天气”完全相同的直连百度 TTS
    // 路径（tsn.baidu.com）合成并播放，不经过花生壳隧道拉取 MP3，
    // 规避隧道流式拉取 socket 105 失败导致无声（已实测天气直连百度可正常播报）。
    // 该通道不依赖 MQTT，后端 MQTT 关闭也能下发；设备侧用自身百度 token，无需后端合成/存文件。
    String content = message.getContent() == null ? "" : message.getContent().trim();
    if (!content.isBlank()) {
      commandService.create(new ControlRequest(message.getDeviceId(), "PLAY_AUDIO " + content));
    } else {
      log.info("设备 {} 的指导文本为空，未生成播报命令", message.getDeviceId());
    }

    message.published();
    if (message.getEventId() != null) {
      timelineService.recordAction(message.getEventId(), "GUIDANCE_SENT", actor,
          "向 " + message.getDeviceId() + " 下发现场指导：" + message.getContent());
    }
    auditLogService.record(actor, "GUIDANCE_SENT", "GUIDANCE", message.getId(), "SUCCESS",
        "向 " + message.getDeviceId() + " 下发现场指导" + (message.getEventId() == null ? "" : "，关联事件 #" + message.getEventId()));
    return message;
  }

  @Transactional(readOnly = true) public List<GuidanceMessage> list(String deviceId) {
    return deviceId == null || deviceId.isBlank()
        ? repository.findTop100ByOrderByCreatedAtDesc()
        : repository.findTop100ByDeviceIdOrderByCreatedAtDesc(deviceId);
  }
}

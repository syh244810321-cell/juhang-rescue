package cn.juhang.rescue.events;

import java.time.OffsetDateTime;
import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class EventTimelineService {
    private final EventTimelineRepository timelineRepository;
    private final RescueEventRepository eventRepository;

    public EventTimelineService(EventTimelineRepository timelineRepository,
                                RescueEventRepository eventRepository) {
        this.timelineRepository = timelineRepository;
        this.eventRepository = eventRepository;
    }

    @Transactional
    public EventTimeline recordCreated(RescueEvent event, String actor, String note) {
        return timelineRepository.save(new EventTimeline(
                event.getId(), "CREATED", normalizeActor(actor), null,
                event.getStatus(), normalizeNote(note), OffsetDateTime.now()));
    }

    @Transactional
    public EventTimeline recordTransition(RescueEvent event, String fromStatus,
                                          String actor, String note) {
        return timelineRepository.save(new EventTimeline(
                event.getId(), "STATUS_CHANGED", normalizeActor(actor), fromStatus,
                event.getStatus(), normalizeNote(note), OffsetDateTime.now()));
    }

    @Transactional
    public EventTimeline recordAction(Long eventId, String action, String actor, String note) {
        return timelineRepository.save(new EventTimeline(
                eventId, action, normalizeActor(actor), null, null,
                normalizeNote(note), OffsetDateTime.now()));
    }

    @Transactional(readOnly = true)
    public List<EventTimeline> list(Long eventId) {
        if (!eventRepository.existsById(eventId)) throw new SosEventService.EventNotFoundException();
        return timelineRepository.findByEventIdOrderByOccurredAtAsc(eventId);
    }

    private static String normalizeActor(String actor) {
        return actor == null || actor.isBlank() ? "SYSTEM" : actor.trim();
    }

    private static String normalizeNote(String note) {
        if (note == null || note.isBlank()) return null;
        String value = note.trim();
        return value.length() <= 200 ? value : value.substring(0, 200);
    }
}

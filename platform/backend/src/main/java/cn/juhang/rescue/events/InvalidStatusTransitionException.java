package cn.juhang.rescue.events;

public class InvalidStatusTransitionException extends RuntimeException {
    private final RescueEventStatus from;
    private final RescueEventStatus to;

    public InvalidStatusTransitionException(RescueEventStatus from, RescueEventStatus to) {
        super("事件状态不能从 " + from + " 变更为 " + to);
        this.from = from;
        this.to = to;
    }

    public RescueEventStatus getFrom() { return from; }
    public RescueEventStatus getTo() { return to; }
}

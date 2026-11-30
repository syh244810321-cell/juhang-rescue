package cn.juhang.rescue.dispatch;

public class InvalidDispatchTransitionException extends RuntimeException {
    private final String from;
    private final String to;

    public InvalidDispatchTransitionException(String from, String to) {
        super("调度任务状态不能从 " + from + " 变更为 " + to);
        this.from = from;
        this.to = to;
    }

    public String getFrom() { return from; }
    public String getTo() { return to; }
}

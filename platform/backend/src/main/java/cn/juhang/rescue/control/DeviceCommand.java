package cn.juhang.rescue.control;

import jakarta.persistence.*;
import java.time.OffsetDateTime;

@Entity @Table(name = "device_commands")
public class DeviceCommand {
  @Id @Column(name = "请求编号", length = 64) private String requestId;
  @Column(name = "设备编号", nullable = false, length = 64) private String deviceId;
  @Column(name = "指令内容", nullable = false, length = 255) private String command;
  @Column(name = "状态", nullable = false, length = 16) private String status;
  @Column(name = "创建时间", nullable = false) private OffsetDateTime createdAt;
  @Column(name = "执行时间") private OffsetDateTime executedAt;
  @Column(name = "错误信息", length = 255) private String error;
    protected DeviceCommand() {}
    DeviceCommand(String requestId, String deviceId, String command) { this.requestId=requestId; this.deviceId=deviceId; this.command=command; status="PENDING"; createdAt=OffsetDateTime.now(); }
    void acknowledge(CommandAckRequest ack) { status=ack.status(); executedAt=ack.executedAt(); error=ack.error(); }
    void timeout() { status="TIMEOUT"; }
    public String getRequestId() { return requestId; }
    public String getDeviceId() { return deviceId; }
    public String getCommand() { return command; }
    public String getStatus() { return status; }
    public OffsetDateTime getCreatedAt() { return createdAt; }
    public OffsetDateTime getExecutedAt() { return executedAt; }
    public String getError() { return error; }
}

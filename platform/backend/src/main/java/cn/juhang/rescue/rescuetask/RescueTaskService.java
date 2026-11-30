package cn.juhang.rescue.rescuetask;

import cn.juhang.rescue.navigation.NavigationService;
import java.util.List;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;

@Service
public class RescueTaskService {
    private final RescueTaskRepository repository;
    private final NavigationService navigationService;

    public RescueTaskService(RescueTaskRepository repository, NavigationService navigationService) {
        this.repository = repository;
        this.navigationService = navigationService;
    }

    @Transactional(readOnly = true)
    public List<RescueTask> list() {
        return repository.findTop100ByOrderByStartTimeDesc();
    }

    /**
     * 创建搜救任务记录（存于 rw 表）。简报字段直接由前端在下发救援地点时随请求传入。
     * detectTargets 为逗号分隔字符串(person,cat,dog)；locationName 含地点名与地址。
     */
    @Transactional
    public RescueTask create(String deviceId, String locationName, String missionType, String scenario,
                             String constraints, String detectTargets) {
        return repository.save(new RescueTask(
                deviceId, locationName, missionType, scenario, constraints, detectTargets));
    }

    @Transactional
    public RescueTask finish(Long id) {
        RescueTask task = repository.findById(id).orElseThrow(NotFoundException::new);
        task.finish();
        // 搜救任务结束时，同步取消该设备的导航目标，避免态势总览继续显示目的地标记。
        navigationService.cancelLinked(task.getDeviceId(), task.getNavigationRequestId());
        return task;
    }

    @Transactional
    public void delete(Long id) {
        RescueTask task = repository.findById(id).orElse(null);
        if (task != null) {
            String deviceId = task.getDeviceId();
            repository.deleteById(id);
            // 删除搜救任务时，同步取消对应设备的导航目标。
            navigationService.cancelLinked(deviceId, task.getNavigationRequestId());
        } else {
            repository.deleteById(id);
        }
    }

    public static class NotFoundException extends RuntimeException {}
    @Transactional
    public void linkNavigation(Long id, String requestId) {
        repository.findById(id).orElseThrow(NotFoundException::new).linkNavigation(requestId);
    }
    @Transactional
    public void linkArea(Long id, Long areaFenceId) {
        repository.findById(id).orElseThrow(NotFoundException::new).linkArea(areaFenceId);
    }
}

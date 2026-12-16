// SPDX-License-Identifier: MIT
import QtQuick
import org.kde.taskmanager as TaskManager

// Lists the windows whose gas can reach this screen, for the window nebulae:
// every normal window on the current desktop and activity that is not
// minimized, maximized or fullscreen, including windows on neighbouring
// screens close enough to spill onto this one. Positions are converted from
// global logical pixels (frame geometry, title bar included) to this screen's.
Item {
    id: watcher

    // This screen, in global logical pixels
    property rect screenGeometry
    // [{x, y, width, height, active, stack, id}] in this screen's coordinates
    property var windows: []
    // Windows further than this outside the screen cannot reach it, nor be a
    // neighbour of one that does.
    readonly property int margin: 200

    function refresh() {
        const sg = screenGeometry;
        const list = [];
        for (let i = 0; i < tasks.count; i++) {
            const index = tasks.index(i, 0);
            const role = (r) => tasks.data(index, r);
            if (!role(TaskManager.AbstractTasksModel.IsWindow)
                    || role(TaskManager.AbstractTasksModel.IsMinimized)
                    || role(TaskManager.AbstractTasksModel.IsMaximized)
                    || role(TaskManager.AbstractTasksModel.IsFullScreen)
                    || role(TaskManager.AbstractTasksModel.IsHidden) === true) {
                continue;
            }
            // Plasma's own surfaces (panels, the desktop) are normally kept out
            // of the model as skip-taskbar windows; make sure.
            const appId = String(role(TaskManager.AbstractTasksModel.AppId) || "");
            if (appId === "org.kde.plasmashell" || appId === "plasmashell") {
                continue;
            }
            const g = role(TaskManager.AbstractTasksModel.Geometry);
            if (!g || g.width <= 1 || g.height <= 1) {
                continue;
            }
            const x = g.x - sg.x, y = g.y - sg.y;
            if (x + g.width < -margin || y + g.height < -margin
                    || x > sg.width + margin || y > sg.height + margin) {
                continue;
            }
            const ids = role(TaskManager.AbstractTasksModel.WinIdList);
            const stack = role(TaskManager.AbstractTasksModel.StackingOrder);
            list.push({
                x: x, y: y, width: g.width, height: g.height,
                active: role(TaskManager.AbstractTasksModel.IsActive) === true,
                stack: typeof stack === "number" ? stack : i,
                id: ids && ids.length > 0 ? String(ids[0]) : appId + i
            });
        }
        // Hand over a new list only when something changed: every new list
        // redraws the screen, which matters while the scene is paused.
        if (JSON.stringify(list) !== JSON.stringify(windows)) {
            windows = list;
        }
    }

    TaskManager.VirtualDesktopInfo {
        id: desktopInfo
    }

    TaskManager.ActivityInfo {
        id: activityInfo
    }

    TaskManager.TasksModel {
        id: tasks

        sortMode: TaskManager.TasksModel.SortDisabled
        groupMode: TaskManager.TasksModel.GroupDisabled

        virtualDesktop: desktopInfo.currentDesktop
        activity: activityInfo.currentActivity

        filterByScreen: false
        filterByVirtualDesktop: true
        filterByActivity: true
        filterMinimized: true

        onCountChanged: refreshTimer.start()
        onDataChanged: refreshTimer.start()
        onModelReset: refreshTimer.start()
        onRowsMoved: refreshTimer.start()
        onVirtualDesktopChanged: refreshTimer.start()
        onActivityChanged: refreshTimer.start()
    }

    onScreenGeometryChanged: refreshTimer.start()

    // Geometry changes arrive in bursts while a window moves: look at most once
    // per frame or so (start() does nothing while the timer runs, so a steady
    // stream of changes cannot hold the refresh off), and the gas follows a
    // dragged window closely.
    Timer {
        id: refreshTimer
        interval: 16
        onTriggered: watcher.refresh()
    }

    Component.onCompleted: refresh()
}

/*
    Afterglow - audio-reactive live wallpaper for KDE Plasma.
    SPDX-License-Identifier: Apache-2.0
*/

import QtQuick
import org.kde.taskmanager as TaskManager

// Watches the windows on one screen (current desktop and activity) and
// reports whether any of them is maximized or fullscreen.
Item {
    id: detector

    property rect screenGeometry
    property bool covered: false

    function refresh() {
        let found = false;
        for (let i = 0; i < tasks.count; i++) {
            const index = tasks.index(i, 0);
            if (tasks.data(index, TaskManager.AbstractTasksModel.IsMinimized)) {
                continue;
            }
            if (tasks.data(index, TaskManager.AbstractTasksModel.IsMaximized)
                    || tasks.data(index, TaskManager.AbstractTasksModel.IsFullScreen)) {
                found = true;
                break;
            }
        }
        covered = found;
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

        screenGeometry: detector.screenGeometry
        virtualDesktop: desktopInfo.currentDesktop
        activity: activityInfo.currentActivity

        filterByScreen: true
        filterByVirtualDesktop: true
        filterByActivity: true
        filterMinimized: true

        onCountChanged: refreshTimer.restart()
        onDataChanged: refreshTimer.restart()
        onModelReset: refreshTimer.restart()
        onVirtualDesktopChanged: refreshTimer.restart()
        onActivityChanged: refreshTimer.restart()
        onScreenGeometryChanged: refreshTimer.restart()
    }

    // Window state changes arrive in bursts; look once they settle.
    Timer {
        id: refreshTimer
        interval: 150
        onTriggered: detector.refresh()
    }

    Component.onCompleted: refresh()
}

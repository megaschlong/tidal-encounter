// SPDX-License-Identifier: MIT
import QtQuick
import QtTest

Item {
    width: 680
    height: 960
    // The wallpaper settings normally get i18n from Plasma.
    function i18n(text) { return text }
    Loader {
        id: settings
        anchors.fill: parent
        source: "../package/contents/ui/config.qml"
    }
    TestCase {
        name: "StarCount"
        when: windowShown
        function test_target() {
            compare(settings.status, Loader.Ready)
            const page = settings.item
            const slider = findChild(page, "starCountSlider")
            const field = findChild(page, "starCountField")
            const reset = findChild(page, "resetStars")
            compare(slider.from, 312500)
            compare(slider.to, 12500000)
            for (let step = 5; step <= 40; ++step) {
                page.cfg_StarCount = step / 20
                compare(slider.value, step * 62500)
                compare(field.value, slider.value)
            }
            slider.forceActiveFocus()
            mouseClick(slider, slider.width - 1, slider.height / 2)
            compare(page.cfg_StarCount, 10)
            compare(field.value, 12500000)
            compare(field.valueFromText(field.displayText, field.locale), 12500000)
            for (let target of [312500, 12345678, 12500000, 3456789]) {
                field.contentItem.forceActiveFocus()
                keyClick(Qt.Key_A, Qt.ControlModifier)
                for (let digit of String(target)) keyClick(digit)
                keyClick(Qt.Key_Return)
                compare(page.cfg_StarCount, target / 1250000)
                compare(slider.value, target)
            }
            mouseClick(reset)
            compare(page.cfg_StarCount, 1)
            compare(slider.value, 1250000)
            compare(field.value, 1250000)
        }
    }
}

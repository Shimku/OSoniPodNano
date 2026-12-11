// SPDX-License-Identifier: MIT
// The iPod's Home button for Jolla's home screen: a short press of Home
// (nano-homekey, which reads the button) calls goHome here, and the home
// screen comes to the front, as a swipe in from the side edge does. The
// init adds "NanoHomeKey {}" to the compositor (compositor.qml).
import QtQuick 2.0
import org.nemomobile.dbus 1.0
import org.nemomobile.lipstick 0.1

Item {
    DBusAdaptor {
        service: "org.nano.homekey"
        path: "/"
        iface: "org.nano.homekey"
        xml: "<interface name=\"org.nano.homekey\"><method name=\"goHome\"/></interface>"
        function goHome() {
            Lipstick.compositor.goToHome()
        }
    }
}

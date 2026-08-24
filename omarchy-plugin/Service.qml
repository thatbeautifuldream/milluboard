import QtQuick
import Quickshell
import Quickshell.Io

Item {
  id: root

  property string omarchyPath: Quickshell.env("OMARCHY_PATH")
  property var shell: null
  property var manifest: null

  readonly property string home: Quickshell.env("HOME")
  readonly property string pluginDir: manifest && manifest.__sourceDir
    ? String(manifest.__sourceDir)
    : home + "/.config/omarchy/plugins/thatbeautifuldream.milluboard-notifications"
  readonly property string stateDir: home + "/.local/state/omarchy"
  readonly property string statePath: stateDir + "/milluboard-notifications.json"

  property bool shuttingDown: false

  function startForwarder() {
    if (forwarder.running || root.shuttingDown) return
    forwarder.command = [
      "setpriv", "--pdeathsig", "TERM",
      "python3", root.pluginDir + "/notify-forwarder",
      "--state", root.statePath
    ]
    forwarder.running = true
  }

  Component.onCompleted: ensureStateDir.running = true
  Component.onDestruction: {
    shuttingDown = true
    restartTimer.stop()
    forwarder.running = false
  }

  Process {
    id: ensureStateDir
    running: false
    command: ["mkdir", "-p", root.stateDir]
    onExited: root.startForwarder()
  }

  Process {
    id: forwarder
    running: false
    command: []

    stdout: SplitParser {
      onRead: function(line) {
        var text = String(line || "").trim()
        if (text !== "") console.log("milluboard-notifications:", text)
      }
    }

    stderr: SplitParser {
      onRead: function(line) {
        var text = String(line || "").trim()
        if (text !== "") console.warn("milluboard-notifications:", text)
      }
    }

    onExited: function(exitCode) {
      if (!root.shuttingDown) restartTimer.restart()
    }
  }

  Timer {
    id: restartTimer
    interval: 5000
    repeat: false
    onTriggered: root.startForwarder()
  }
}

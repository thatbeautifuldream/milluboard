import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Ui

BarWidget {
  id: root
  moduleName: "thatbeautifuldream.milluboard-notifications"

  readonly property string statePath: Quickshell.env("HOME") + "/.local/state/omarchy/milluboard-notifications.json"
  property string boardUrl: "http://192.168.1.15"
  property bool configured: false
  property bool connected: false
  property string phase: "Starting"
  property string lastMessage: ""
  property string lastError: ""

  function applyState(raw) {
    var text = String(raw || "").trim()
    if (text === "") return
    try {
      var state = JSON.parse(text)
      boardUrl = String(state.board_url || boardUrl)
      configured = state.configured === true
      connected = state.connected === true
      phase = String(state.phase || (connected ? "Online" : "Waiting"))
      lastMessage = String(state.last_message || "")
      lastError = String(state.last_error || "")
    } catch (e) {
      configured = false
      connected = false
      phase = "State error"
      lastError = e.toString()
    }
  }

  readonly property string tooltip: {
    var parts = ["MilluBoard " + phase]
    if (lastMessage !== "") parts.push("Last: " + lastMessage)
    if (lastError !== "") parts.push(lastError)
    parts.push(boardUrl)
    return parts.join("\n")
  }

  implicitWidth: button.implicitWidth
  implicitHeight: button.implicitHeight

  FileView {
    id: stateFile
    path: root.statePath
    watchChanges: true
    printErrors: false
    onLoaded: root.applyState(text())
  }

  Timer {
    interval: 5000
    repeat: true
    running: true
    triggeredOnStart: true
    onTriggered: stateFile.reload()
  }

  BarIconButton {
    id: button
    anchors.fill: parent
    bar: root.bar
    iconComponent: milluBoardIcon
    tooltipText: root.tooltip
    active: root.connected
    activeColor: Color.accent
    dimmed: !root.configured || !root.connected

    onPressed: function(button) {
      Quickshell.execDetached(["uwsm-app", "--", "xdg-open", root.boardUrl])
    }
  }

  Component {
    id: milluBoardIcon

    MilluBoardIcon {
      color: button.active && button.useActiveColor ? button.activeColor : button.foreground
      iconSize: parent ? Math.min(parent.width, parent.height) : Style.font.icon
    }
  }
}

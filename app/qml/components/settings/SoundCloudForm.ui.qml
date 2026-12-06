/*
 * Copyright (C) 2026 SFG545
 *
 * This file is part of Orchard.
 *
 * Orchard is free software: you can redistribute it and/or modify it under the
 * terms of the GNU Affero General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option) any
 * later version.
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root

    property string status: "disconnected"
    property bool loginAvailable: true
    property bool connected: false
    property string username: ""
    property bool enteringToken: false
    property string message: ""
    property bool messageIsError: false
    property string relayUrl: ""
    property bool hideSnippets: false
    property alias loginButton: loginButton
    property alias tokenToggleButton: tokenToggleButton
    property alias cancelButton: cancelButton
    property alias disconnectButton: disconnectButton
    property alias tokenField: tokenField
    property alias saveTokenButton: saveTokenButton
    property alias relayField: relayField
    property alias saveRelayButton: saveRelayButton
    property alias resetRelayButton: resetRelayButton
    property alias hideSnippetsSwitch: hideSnippetsSwitch

    spacing: 16

    SettingsHint {
        text: qsTr("Search SoundCloud alongside Apple Music, mix tracks in one queue, and sync likes and playlists with your SoundCloud account.")
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 12

        SettingsHint {
            text: root.status === "restoring" ? qsTr("Checking for a saved SoundCloud login…")
                : root.status === "connecting" ? qsTr("Log in to SoundCloud in the window that opened.")
                : root.status === "connected"
                    ? (root.username ? qsTr("Connected as %1.").arg(root.username) : qsTr("Connected to SoundCloud."))
                : root.loginAvailable
                    ? qsTr("Log in to SoundCloud, or paste your oauth_token cookie.")
                    : qsTr("Paste your oauth_token cookie from soundcloud.com.")
        }

        SettingsButton {
            id: loginButton
            visible: root.loginAvailable && (root.status === "disconnected" || root.status === "restoring")
            enabled: root.status === "disconnected"
            highlighted: true
            text: qsTr("Log in to SoundCloud")
        }

        SettingsButton {
            id: tokenToggleButton
            visible: root.status === "disconnected"
            text: root.enteringToken ? qsTr("Cancel") : qsTr("Enter token")
        }

        SettingsButton {
            id: cancelButton
            visible: root.status === "connecting"
            text: qsTr("Cancel")
        }

        SettingsButton {
            id: disconnectButton
            visible: root.connected
            text: qsTr("Disconnect")
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: root.enteringToken && root.status === "disconnected"
        spacing: 8

        TextField {
            id: tokenField
            Layout.fillWidth: true
            implicitHeight: 40
            leftPadding: 14
            rightPadding: 14
            echoMode: TextInput.Password
            placeholderText: qsTr("Paste the oauth_token cookie")
            placeholderTextColor: "#727970"
            color: "#f0eee7"
            font.family: "Inter"
            font.pixelSize: 13
            Accessible.name: qsTr("SoundCloud oauth_token cookie")

            background: Rectangle {
                radius: 10
                color: "#1b201c"
                border.color: tokenField.activeFocus ? OrchardAppearance.accent : "#3a413b"
            }
        }

        SettingsButton {
            id: saveTokenButton
            text: qsTr("Save")
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 6

        SettingsFieldLabel {
            text: qsTr("Geo-unblock relay URL")
        }

        SettingsHint {
            text: qsTr("Used only to resolve stream URLs for region-blocked tracks. Audio still streams directly from SoundCloud CDN.")
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            TextField {
                id: relayField
                Layout.fillWidth: true
                implicitHeight: 40
                leftPadding: 14
                rightPadding: 14
                text: root.relayUrl
                placeholderText: qsTr("https://orchard-sc-relay.vercel.app (leave empty to disable)")
                placeholderTextColor: "#727970"
                color: "#f0eee7"
                font.family: "Inter"
                font.pixelSize: 13
                Accessible.name: qsTr("SoundCloud geo-unblock relay URL")

                background: Rectangle {
                    radius: 10
                    color: "#1b201c"
                    border.color: relayField.activeFocus ? OrchardAppearance.accent : "#3a413b"
                }
            }

            SettingsButton {
                id: saveRelayButton
                text: qsTr("Apply")
            }

            SettingsButton {
                id: resetRelayButton
                text: qsTr("Default")
            }
        }
    }

    SettingsRow {
        Layout.fillWidth: true
        title: qsTr("Hide Go+ 30-second previews")
        description: qsTr("Skip SoundCloud Go+ preview snippets in search and library lists.")

        SettingsSwitch {
            id: hideSnippetsSwitch
            checked: root.hideSnippets
        }
    }

    SettingsHint {
        visible: root.message !== ""
        text: root.message
        color: root.messageIsError ? "#e06c65" : "#9ca89e"
    }
}

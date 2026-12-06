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

SoundCloudForm {
    id: root

    status: OrchardSoundCloud.status
    loginAvailable: OrchardSoundCloud.loginAvailable
    connected: OrchardSoundCloud.connected
    username: OrchardSoundCloud.username
    message: OrchardSoundCloud.message
    messageIsError: OrchardSoundCloud.messageIsError
    relayUrl: OrchardSoundCloud.relayUrl
    hideSnippets: OrchardSoundCloud.hideSnippets

    loginButton.onClicked: {
        root.enteringToken = false
        OrchardSoundCloud.connectAccount()
    }
    tokenToggleButton.onClicked: {
        root.enteringToken = !root.enteringToken
        if (root.enteringToken)
            tokenField.forceActiveFocus()
        else
            tokenField.text = ""
    }
    cancelButton.onClicked: OrchardSoundCloud.cancelConnection()
    disconnectButton.onClicked: OrchardSoundCloud.disconnectAccount()
    saveTokenButton.onClicked: {
        OrchardSoundCloud.saveToken(tokenField.text)
        tokenField.text = ""
        root.enteringToken = false
    }
    tokenField.onAccepted: saveTokenButton.clicked()
    saveRelayButton.onClicked: OrchardSoundCloud.relayUrl = relayField.text
    relayField.onAccepted: saveRelayButton.clicked()
    resetRelayButton.onClicked: OrchardSoundCloud.resetRelayUrl()
    hideSnippetsSwitch.onToggled: OrchardSoundCloud.hideSnippets = hideSnippetsSwitch.checked
}

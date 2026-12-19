import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// "Web Cleanup Recommendations": shows the last link check and asks before anything is removed.
// Two groups: "Recommended for cleanup" (confirmed BROKEN only) and "Needs manual verification" (everything else
// that is a problem). Working links appear in neither. Open Link only opens the original address in the default
// browser; it never changes data. Approve & Clean removes the recommended cards (C++ WebCleanup::cleanup, which
// rechecks each one first).
AppDialog {
    id: dlg
    title: "Web Cleanup Recommendations"
    width: Math.min(600, (Overlay.overlay ? Overlay.overlay.width : 600) - 40)

    property var report: ({})
    property var summary: null   // set after cleanup: {cleaned, skipped, failed, remaining, backup}
    property var expandedUrls: ({})  // id -> true when the full URL is shown
    property var openNotes: ({})     // id -> feedback text after pressing Open Link
    readonly property var recommended: (report.items || []).filter(i => i.cleanable)
    readonly property var others: (report.items || []).filter(i => !i.cleanable)

    function review(rep) {
        dlg.report = rep
        dlg.summary = null
        dlg.expandedUrls = ({})
        dlg.openNotes = ({})
        dlg.open()
    }

    function stateText(item) {
        const map = { CONFIRMED_BROKEN: "Confirmed gone: 404/410 on two checks, domain active",
                      POSSIBLY_MOVED: "Possibly moved: verify manually before any change",
                      INVALID_URL: "Invalid address",
                      AUTHENTICATION_REQUIRED: "Sign-in required: open it in your browser to verify",
                      ACCESS_RESTRICTED: "Access denied (HTTP 403): open it to verify",
                      TEMPORARY_FAILURE: "Temporary failure: try again later",
                      UNVERIFIED: "Unverified: verify manually",
                      REDIRECTED_TO_VALID_RESOURCE: "Works after redirect",
                      VERIFIED_WORKING: "Works",
                      SKIPPED: "Not checked" }
        return map[item.state] || item.state
    }

    function setNote(id, text) {
        const m = Object.assign({}, dlg.openNotes)
        m[id] = text
        dlg.openNotes = m
    }

    function toggleFull(id) {
        const m = Object.assign({}, dlg.expandedUrls)
        m[id] = !m[id]
        dlg.expandedUrls = m
    }

    // Opens the exact stored address in the default browser. Does not close the dialog or change any data.
    function openLink(id, url) {
        if (!/^https?:\/\//i.test(url || "")) {
            setNote(id, "Not opened: this is not a web address.")
            return
        }
        const ok = Qt.openUrlExternally(url)
        setNote(id, ok ? "Opened in your default browser. Your cleanup review is still open."
                       : "Could not open a browser. Copy the address and open it manually.")
    }

    Connections {
        target: core.webCleanup
        function onCleanupFinished(s) {
            dlg.summary = s
            if (!dlg.opened) dlg.open()
        }
    }

    // One row per link; shared by both groups.
    Component {
        id: linkRow
        ColumnLayout {
            id: row
            required property var modelData
            width: ListView.view ? ListView.view.width : 500
            spacing: 3

            readonly property bool showFull: dlg.expandedUrls[modelData.id] === true
            readonly property bool webAddress: /^https?:\/\//i.test(modelData.url || "")

            // 1. Name
            Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                color: dlg.th.text
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                text: modelData.name || "(unnamed link)"
            }

            // 2. Original URL: truncated by default, full and wrapped when expanded
            Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                color: dlg.th.subtext
                font.pixelSize: 12
                wrapMode: row.showFull ? Text.WrapAnywhere : Text.NoWrap
                elide: row.showFull ? Text.ElideNone : Text.ElideMiddle
                maximumLineCount: row.showFull ? 0 : 1
                text: modelData.url || ""
            }

            // 3. Actions: Open Link (per URL), show/hide full URL, feedback
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                AppButton {
                    text: "Open Link"
                    enabled: row.webAddress
                    onClicked: dlg.openLink(modelData.id, modelData.url)
                }
                AppButton {
                    text: row.showFull ? "Hide full URL" : "Show full URL"
                    onClicked: dlg.toggleFull(modelData.id)
                }
                Text {
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    color: dlg.th.accent
                    font.pixelSize: 12
                    wrapMode: Text.Wrap
                    text: dlg.openNotes[modelData.id] || ""
                }
            }

            // 4. Validation status and location
            Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                color: dlg.th.subtext
                font.pixelSize: 12
                wrapMode: Text.Wrap
                text: "Status: " + dlg.stateText(modelData)
                      + "   ·   Location: " + ((modelData.collections && modelData.collections.length)
                                              ? modelData.collections.join(", ") : "not in a collection")
            }

            // 5. Cleanup recommendation
            Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                color: modelData.cleanable ? dlg.th.accent : dlg.th.subtext
                font.pixelSize: 12
                wrapMode: Text.Wrap
                text: "Recommendation: " + (modelData.cleanable ? "remove (confirmed gone)" : "keep (verify manually)")
            }
        }
    }

    Text {
        Layout.fillWidth: true
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: dlg.th.subtext
        visible: dlg.summary === null
        text: "Only links confirmed gone are recommended for removal. Everything else needs your check: open each link yourself, then approve the recommended cleanup or keep everything as is."
    }

    // ---- review ----
    ColumnLayout {
        Layout.fillWidth: true
        visible: dlg.summary === null
        spacing: 8

        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            color: dlg.th.text
            wrapMode: Text.Wrap
            text: "Scanned: " + (dlg.report.scanned || 0) + " link(s)   ·   Recommended: " + dlg.recommended.length
                  + "   ·   Needs manual verification: " + dlg.others.length
                  + (dlg.report.checkedAt ? "   ·   Checked " + Qt.formatDateTime(new Date(dlg.report.checkedAt), "d MMM, hh:mm") : "")
        }

        // Group 1: confirmed 404/410 only
        Text {
            Layout.fillWidth: true
            Layout.topMargin: 4
            textFormat: Text.PlainText
            color: dlg.th.text
            font.weight: Font.DemiBold
            visible: dlg.recommended.length > 0
            text: "Recommended for cleanup (" + dlg.recommended.length + ")"
        }
        ListView {
            id: recommendedList
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 200)
            clip: true
            spacing: 10
            visible: dlg.recommended.length > 0
            model: dlg.recommended
            delegate: linkRow
        }

        // Group 2: everything else that is a problem; never deleted
        Text {
            Layout.fillWidth: true
            Layout.topMargin: 4
            textFormat: Text.PlainText
            color: dlg.th.text
            font.weight: Font.DemiBold
            visible: dlg.others.length > 0
            text: "Needs manual verification (" + dlg.others.length + ")"
        }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            color: dlg.th.subtext
            font.pixelSize: 12
            wrapMode: Text.Wrap
            visible: dlg.others.length > 0
            text: "Sign-in, access, temporary and unknown results are kept. Open the link to check it yourself."
        }
        ListView {
            id: othersList
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 240)
            clip: true
            spacing: 10
            visible: dlg.others.length > 0
            model: dlg.others
            delegate: linkRow
        }

        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            textFormat: Text.PlainText
            color: dlg.th.subtext
            visible: (dlg.report.items || []).length === 0
            text: "Every web link answered. Nothing to clean up."
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            spacing: 8
            Item { Layout.fillWidth: true }
            AppButton {
                text: "Keep As Is"
                onClicked: dlg.close()
            }
            AppButton {
                text: "Approve & Clean"
                primary: true
                enabled: dlg.recommended.length > 0 && !core.webCleanup.busy
                onClicked: {
                    const ids = dlg.recommended.map(i => i.id)
                    core.webCleanup.cleanup(ids)
                }
            }
        }
    }

    // ---- cleanup summary ----
    ColumnLayout {
        Layout.fillWidth: true
        visible: dlg.summary !== null
        spacing: 8

        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            color: dlg.th.text
            wrapMode: Text.Wrap
            text: dlg.summary && dlg.summary.ok === false
                  ? (dlg.summary.error || "Cleanup did not run.")
                  : "Cleaned: " + (dlg.summary ? dlg.summary.cleaned.length : 0)
                    + "   ·   Skipped: " + (dlg.summary ? dlg.summary.skipped.length : 0)
                    + "   ·   Failed: " + (dlg.summary ? dlg.summary.failed.length : 0)
                    + "   ·   Remaining: " + (dlg.summary ? dlg.summary.remaining.length : 0)
        }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            color: dlg.th.subtext
            font.pixelSize: 12
            wrapMode: Text.Wrap
            visible: dlg.summary && dlg.summary.backup
            text: "Backup written before cleanup: " + (dlg.summary ? dlg.summary.backup : "")
        }
        Text {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            color: dlg.th.subtext
            font.pixelSize: 12
            wrapMode: Text.Wrap
            visible: dlg.summary && dlg.summary.failed && dlg.summary.failed.length > 0
            text: "Failed: " + (dlg.summary && dlg.summary.failed ? dlg.summary.failed.map(f => f.name + " (" + f.reason + ")").join("; ") : "")
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            Item { Layout.fillWidth: true }
            AppButton {
                text: "Done"
                primary: true
                onClicked: dlg.close()
            }
        }
    }
}

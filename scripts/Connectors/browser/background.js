// Chrome runs this as a service worker; Firefox has none and loads both files from the manifest.
if (typeof importScripts === "function") importScripts("dockly.js");

// ok: true = added, false = failed, "same" = already in Dockly (nothing new stored)
function flash(ok) {
  const color = ok === "same" ? "#0891b2" : ok ? "#00b8d9" : "#e5484d";
  const text = ok === "same" ? "=" : ok ? "OK" : "!";
  chrome.action.setBadgeBackgroundColor({ color });
  chrome.action.setBadgeText({ text });
  setTimeout(() => refreshBadge(), 2000);
}

// Report what Dockly actually stored, not just that the request got through.
function flashAdd(r) {
  flash(r && !r.added && r.existing ? "same" : true);
}

// Toolbar badge for the active tab: a check when the page is already in Dockly, "+" when one of
// your sites covers it. Silent when not paired or Dockly isn't running.
async function refreshBadge() {
  try {
    const [tab] = await chrome.tabs.query({ active: true, currentWindow: true });
    if (!tab || !tab.url) return chrome.action.setBadgeText({ text: "" });
    const [m] = await Dockly.match([tab.url]);
    if (m && m.exists) {
      chrome.action.setBadgeBackgroundColor({ color: "#3ddc97" });
      chrome.action.setBadgeText({ text: "\u2713" });
    } else if (m && m.site) {
      chrome.action.setBadgeBackgroundColor({ color: "#0891b2" });
      chrome.action.setBadgeText({ text: "+" });
    } else {
      chrome.action.setBadgeText({ text: "" });
    }
  } catch (e) {
    chrome.action.setBadgeText({ text: "" });
  }
}

chrome.tabs.onActivated.addListener(refreshBadge);
chrome.tabs.onUpdated.addListener((id, change, tab) => { if (change.status === "complete" && tab.active) refreshBadge(); });
chrome.windows.onFocusChanged.addListener(refreshBadge);

chrome.runtime.onInstalled.addListener(() => {
  chrome.contextMenus.removeAll(() => {
    chrome.contextMenus.create({ id: "dockly-link", title: "Add link to Dockly", contexts: ["link"] });
    chrome.contextMenus.create({ id: "dockly-page", title: "Add this page to Dockly", contexts: ["page"] });
    chrome.contextMenus.create({ id: "dockly-tabs", title: "Add all tabs in this window to Dockly", contexts: ["page", "action"] });
  });
});

async function addTabs(windowId) {
  const tabs = await chrome.tabs.query({ windowId });
  return Dockly.add(tabs.map((t) => ({ url: t.url, title: t.title })));
}

chrome.contextMenus.onClicked.addListener(async (info, tab) => {
  try {
    let r;
    if (info.menuItemId === "dockly-tabs") r = await addTabs(tab.windowId);
    else r = await Dockly.add([info.menuItemId === "dockly-link"
      ? { url: info.linkUrl, title: info.selectionText || "" }
      : { url: tab.url, title: tab.title }]);
    flashAdd(r);
  } catch (e) {
    flash(false);
  }
});

// Keyboard shortcuts (change them at chrome://extensions/shortcuts)
chrome.commands.onCommand.addListener(async (command) => {
  try {
    const [tab] = await chrome.tabs.query({ active: true, currentWindow: true });
    let r;
    if (command === "add-page") r = await Dockly.add([{ url: tab.url, title: tab.title }]);
    else if (command === "add-tabs") r = await addTabs(tab.windowId);
    flashAdd(r);
  } catch (e) {
    flash(false);
  }
});

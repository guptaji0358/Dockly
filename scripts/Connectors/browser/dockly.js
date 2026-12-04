// Talks to the Dockly app on this PC. Dockly listens on 127.0.0.1 only; the pairing code copied
// from Dockly (Connectors page) holds the port and a secret token.
const Dockly = {
  async config() {
    const { pair } = await chrome.storage.local.get("pair");
    if (!pair || pair.indexOf(".") < 1) return null;
    const i = pair.indexOf(".");
    return { port: pair.slice(0, i), token: pair.slice(i + 1) };
  },

  // Is it really Dockly on that port? It must sign a random number with the shared token. Until it has,
  // neither the token nor any page address is sent: another program may have taken the port.
  async verify(c) {
    const hex = (bytes) => Array.from(new Uint8Array(bytes), (b) => b.toString(16).padStart(2, "0")).join("");
    const nonce = hex(crypto.getRandomValues(new Uint8Array(16)));
    let res;
    try {
      res = await fetch(`http://127.0.0.1:${c.port}/hello?nonce=${nonce}`);
    } catch (e) {
      throw new Error("Dockly isn't running, or the browser connector is switched off.");
    }
    const json = await res.json().catch(() => ({}));
    const text = new TextEncoder();
    const key = await crypto.subtle.importKey("raw", text.encode(c.token), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
    const expected = hex(await crypto.subtle.sign("HMAC", key, text.encode(`${nonce}:${c.port}`)));
    if (!res.ok || json.proof !== expected)
      throw new Error("Couldn't confirm this is your Dockly. Update Dockly, then copy the pairing code again.");
  },

  async call(path, body) {
    const c = await this.config();
    if (!c) throw new Error("Not paired yet - paste the pairing code from Dockly.");
    await this.verify(c);
    let res;
    try {
      res = await fetch(`http://127.0.0.1:${c.port}${path}`, {
        method: body ? "POST" : "GET",
        headers: { Authorization: "Bearer " + c.token, "Content-Type": "application/json" },
        body: body ? JSON.stringify(body) : undefined,
      });
    } catch (e) {
      throw new Error("Dockly isn't running, or the browser connector is switched off.");
    }
    const json = await res.json().catch(() => ({}));
    if (!res.ok) throw new Error(json.error || "Dockly answered " + res.status);
    return json;
  },

  ping() { return this.call("/ping"); },
  // For each url: {exists, host, site?, group?} (already saved? which site would take it?)
  async match(urls) {
    const list = urls.filter((u) => /^https?:\/\//i.test(u));
    if (!list.length) return [];
    return (await this.call("/match", { urls: list })).results;
  },
  addSite(site) { return this.call("/site", site); },
  // placement: "" = follow the site rules, "__none__" = leave loose, otherwise a group name
  add(items, collection, placement) {
    const list = items
      .filter((t) => /^https?:\/\//i.test(t.url))
      .map((t) => ({
        url: t.url, title: t.title || "", collection, icon: t.icon,
        group: placement && placement !== "__none__" ? placement : undefined,
        noAuto: placement === "__none__" ? true : undefined,
      }));
    return this.call("/add", { items: list });
  },
};

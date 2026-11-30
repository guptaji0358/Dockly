import { createServer } from "node:http";
import { readFile, stat } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, "..");
const publicDir = path.join(root, "dist");

const mime = {
  ".html": "text/html; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".svg": "image/svg+xml",
  ".png": "image/png",
  ".ico": "image/x-icon",
  ".json": "application/json; charset=utf-8",
  ".txt": "text/plain; charset=utf-8",
  ".xml": "application/xml; charset=utf-8",
  ".webp": "image/webp",
  ".woff2": "font/woff2"
};

const portArg = process.argv.indexOf("--port");
const port = Number(portArg > -1 ? process.argv[portArg + 1] : process.env.PORT || 4173);

async function resolvePath(urlPath) {
  const decoded = decodeURIComponent(urlPath.split("?")[0]);
  const clean = decoded === "/" ? "/index.html" : decoded;
  const candidate = path.resolve(publicDir, `.${clean}`);
  if (candidate !== publicDir && !candidate.startsWith(publicDir + path.sep)) return null;
  try {
    const info = await stat(candidate);
    return info.isDirectory() ? path.join(candidate, "index.html") : candidate;
  } catch {
    return null;
  }
}

const server = createServer(async (req, res) => {
  const file = await resolvePath(req.url || "/");
  if (!file) {
    res.writeHead(404, { "Content-Type": "text/html; charset=utf-8" });
    res.end("<!doctype html><title>404</title><h1>Page not found</h1><p><a href='/'>Back to Dockly</a></p>");
    return;
  }
  try {
    const body = await readFile(file);
    res.writeHead(200, {
      "Content-Type": mime[path.extname(file).toLowerCase()] || "application/octet-stream",
      "Cache-Control": "no-cache"
    });
    res.end(body);
  } catch {
    res.writeHead(500, { "Content-Type": "text/plain; charset=utf-8" });
    res.end("Could not read the requested file.");
  }
});

server.listen(port, "127.0.0.1", () => {
  console.log(`Dockly website preview: http://127.0.0.1:${port}/`);
  console.log("Press Ctrl+C to stop.");
});

import { cp, mkdir, readdir, readFile, rm, stat } from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, "..");
const src = path.join(root, "src");
const out = path.join(root, "dist");

async function walk(dir) {
  const entries = await readdir(dir, { withFileTypes: true });
  const files = await Promise.all(
    entries.map((entry) => {
      const full = path.join(dir, entry.name);
      return entry.isDirectory() ? walk(full) : Promise.resolve(full);
    })
  );
  return files.flat();
}

async function exists(file) {
  try {
    await stat(file);
    return true;
  } catch {
    return false;
  }
}

function localTargets(html) {
  const targets = [];
  const pattern = /(?:href|src)="([^"]+)"/g;
  for (const match of html.matchAll(pattern)) {
    const value = match[1].trim();
    if (
      !value ||
      value.startsWith("#") ||
      value.startsWith("http:") ||
      value.startsWith("https:") ||
      value.startsWith("mailto:") ||
      value.startsWith("data:") ||
      value.startsWith("javascript:")
    ) {
      continue;
    }
    targets.push(value.split(/[?#]/)[0]);
  }
  return targets;
}

async function validate(pages) {
  const problems = [];
  for (const page of pages) {
    const html = await readFile(page, "utf8");
    const ids = new Set([...html.matchAll(/\bid="([^"]+)"/g)].map((m) => m[1]));
    for (const target of localTargets(html)) {
      if (!target) continue;
      const file = path.resolve(path.dirname(page), target);
      if (!(await exists(file))) {
        problems.push(`${path.relative(root, page)} -> missing ${target}`);
      }
    }
    const hashes = [...html.matchAll(/href="#([^"]+)"/g)].map((m) => m[1]);
    const externalHashes = [...html.matchAll(/href="([^"#]+\.html)#([^"]+)"/g)];
    for (const id of hashes) {
      if (!ids.has(id)) problems.push(`${path.relative(root, page)} -> missing #${id}`);
    }
    for (const [, , id] of externalHashes) {
      const targetPage = externalHashes.find((m) => m[2] === id);
      if (!targetPage) continue;
      const linkedPage = path.resolve(path.dirname(page), targetPage[1]);
      if (await exists(linkedPage)) {
        const linkedHtml = await readFile(linkedPage, "utf8");
        if (!new Set([...linkedHtml.matchAll(/\bid="([^"]+)"/g)].map((m) => m[1])).has(id)) {
          problems.push(`${path.relative(root, page)} -> missing #${id} in ${targetPage[1]}`);
        }
      }
    }
  }
  return problems;
}

async function main() {
  await rm(out, { recursive: true, force: true });
  await mkdir(out, { recursive: true });
  await cp(src, out, { recursive: true });

  const all = await walk(src);
  const pages = all.filter((file) => file.endsWith(".html"));
  const problems = await validate(pages);
  if (problems.length) {
    console.error("Build validation failed:");
    for (const problem of problems) console.error(`  - ${problem}`);
    process.exitCode = 1;
    return;
  }

  console.log(`Built ${pages.length} pages and ${all.length - pages.length} assets into website/dist`);
  console.log("Internal links and anchor targets validated.");
}

main().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});

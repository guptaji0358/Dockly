# Dockly website

This directory is the isolated website project for **Dockly**. It is intentionally self-contained: no application source is modified, and the site has no runtime or build dependencies outside Node.js.

The site is designed as a landscape-first desktop product presentation with a restrained, premium visual system. It focuses on Dockly's actual capabilities and includes a clearly marked placeholder for owner-provided installation/distribution information.

## Commands

Run these from this directory:

```powershell
npm run build      # generates dist/
npm run preview    # serves dist/ at http://127.0.0.1:4173/
```

Or combine both:

```powershell
npm start
```

Use a different port with `node scripts/serve.mjs --port 4300`.

## Structure

```
website/
├── src/                 # editable site source
│   ├── branding/
│   │   └── logos/
│   │       └── claude-code/
│   │           ├── claude.png   # original attribution icon, unmodified
│   │           └── SOURCE.txt   # source URL, dimensions and SHA-256
│   ├── assets/
│   │   ├── css/         # design system and responsive styles
│   │   ├── img/         # original SVG illustrations and mark
│   │   └── icons/       # copies of the browser extension icons
│   ├── *.html           # pages
│   ├── robots.txt
│   └── sitemap.xml
├── scripts/             # build and local preview tools
├── dist/                # generated output (do not edit)
├── package.json
└── README.md
```

## Official identity and attribution

All pages, package metadata and site documentation use the official company metadata:

```text
CompanyName = "Robin Gupta Studios"
AuthorName = "Robin Gupta"
Copyright = "Copyright © Robin Gupta"
Trademark = "RGS™"
BuiltWith = "Claude Code"
```

The site visibly acknowledges its development tooling with the text **Built with Claude Code** and a local copy of the icon from the RobinLab logo vault. This acknowledges the tool only; it does not imply that Claude or Anthropic owns the software or is its publisher. Robin Gupta Studios remains the company identity, and Robin Gupta remains the author attribution.

### Icon provenance

- Source page: <https://roveuth.com/logos>
- Catalogue path: `LOGO/Ai/claude.png`
- Original file endpoint: `https://roveuth.com/api/collection/file?path=LOGO%2FAi%2Fclaude.png`
- Local copy: `src/branding/logos/claude-code/claude.png`
- Original format: PNG, 1254 × 1254, 892351 bytes
- SHA-256: `3004D9AC4B6FB55788BE33DF2FBDFB0D4399B638FE052E26EC624362F295154A`

The vault exposes one Claude-branded mark in its AI category and no separately named Claude Code asset, so that original mark is used as the Claude Code attribution icon. It was copied byte-for-byte from the catalogue's original-file endpoint. It was not redrawn, resized, re-encoded, watermarked or compressed; transparency and source quality are preserved. `SOURCE.txt` beside the icon records the same provenance.

## Content notes

- Product details are taken from the Dockly application source and root README that were present when this site was built.
- There were no dedicated application screenshots in the source tree. Interface previews are original web illustrations inspired by the QML views, not captured screenshots.
- No pairing codes, credentials, environment files or private data are included. The browser icon PNGs are the only binary assets copied from the application.
- The Claude Code attribution icon was copied from the public RobinLab logo vault, not from the Dockly application.
- `src/sitemap.xml` uses the local preview address as a placeholder; replace it with the real domain only if the site is ever published.

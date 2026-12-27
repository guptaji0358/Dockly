# FolioKit

A modular collection of 9 independent, reusable AI agent skills for transforming an existing software repository into a professional application showcase website (inspired by clean, focused developer showcases such as `https://roveuth.com/projects/`).

Each skill operates independently through documented shared project files and structured task handoffs. There is **no mandatory master orchestrator skill**: a coding agent can invoke any single skill on demand or chain multiple skills in parallel and sequence.

## Included Skills

| Skill | Primary Responsibility | Primary Shared Output |
| :--- | :--- | :--- |
| [`project-analysis`](./project-analysis/SKILL.md) | Inspects repo code, READMEs, configs, assets, and existing branding into verified facts. | `.showcase-workspace/project-brief.json` |
| [`application-research`](./application-research/SKILL.md) | Benchmarks comparable apps and reference showcase sites for positioning. | `.showcase-workspace/research-notes.md` |
| [`content-development`](./content-development/SKILL.md) | Writes grounded showcase copy, CTAs, and owner-reserved placeholders. | `.showcase-workspace/content-deck.md` |
| [`asset-management`](./asset-management/SKILL.md) | Audits, selects, optimizes, and catalogs real screenshots, icons, and previews. | `.showcase-workspace/asset-manifest.json` |
| [`ui-ux-design`](./ui-ux-design/SKILL.md) | Defines design tokens, typography, color rules, layout wireframes, and states. | `.showcase-workspace/design-system.md` |
| [`website-architecture`](./website-architecture/SKILL.md) | Selects a justified tech stack, sitemap, component hierarchy, and data schema. | `.showcase-workspace/architecture-spec.md` |
| [`frontend-development`](./frontend-development/SKILL.md) | Builds the showcase website from approved specs, copy, tokens, and assets. | Site source directory + `.showcase-workspace/build-log.md` |
| [`seo-optimization`](./seo-optimization/SKILL.md) | Adds metadata, Open Graph tags, JSON-LD, sitemap, robots, and semantic checks. | `.showcase-workspace/seo-report.md` |
| [`quality-assurance`](./quality-assurance/SKILL.md) | Audits factual accuracy, links, assets, accessibility, responsiveness, and polish. | `.showcase-workspace/qa-report.md` |

## Shared Collaboration Infrastructure

- [`shared/COMMUNICATION_PROTOCOL.md`](./shared/COMMUNICATION_PROTOCOL.md) - Workspace layout, single-writer ownership, evidence tagging, and conflict resolution.
- [`shared/TASK_HANDOFF_SPEC.md`](./shared/TASK_HANDOFF_SPEC.md) - Structured 9-field handoff schema and reusable template.
- [`shared/DEPENDENCY_MAP.md`](./shared/DEPENDENCY_MAP.md) - Visual DAG, dependency matrix, parallel tracks, and standalone entry points.
- [`shared/VALIDATION_REPORT.md`](./shared/VALIDATION_REPORT.md) - Verified structural and cross-skill audit results.

## Reference Showcase Characteristics

Based on the `https://roveuth.com/projects/` showcase pattern, target websites emphasize:

- Clear index/overview cards with category badge, app name, short value proposition, and action link.
- Individual showcase pages with minimal sticky navigation (`All Projects` back link and concise section anchors).
- Hero introduction with brand mark, tagline, and primary CTA (or explicit owner-reserved placeholder when download/install details are not yet published).
- Real screenshots, UI previews, or clearly labeled illustrations with descriptive captions.
- Concise feature highlights, technology stack summary, privacy/offline notes, and sibling project cross-links.
- No requirement for exhaustive technical API documentation.

## Core Guardrails

1. **Evidence over assumption**: Never invent application features, benchmarks, pricing, download URLs, or installation instructions.
2. **Independent execution**: Every skill can run standalone when given its documented required inputs.
3. **Technology neutrality**: Select frameworks and build tools based on repository evidence and project needs, never a hardcoded stack.
4. **Explicit owner gaps**: Mark missing assets, unconfirmed copy, or unpublished distribution links as `owner_input_required` instead of guessing.
5. **Single-writer shared state**: Skills communicate through `.showcase-workspace/` files and structured handoffs, never undocumented chat context.

## Quick Start

1. Create a `.showcase-workspace/` folder at the root of the website project (or a separate documentation workspace).
2. Run `project-analysis` to extract verified repository evidence into `project-brief.json`.
3. Optionally run `application-research` in parallel to gather positioning and showcase benchmarks.
4. Generate a handoff record (using `shared/TASK_HANDOFF_SPEC.md`) for each downstream skill you invoke:
   - `content-development`, `asset-management`, and `ui-ux-design` can run in parallel after `project-analysis`.
   - `website-architecture` runs once `project-brief.json` and `design-system.md` (or minimum brand constraints) are ready.
   - `frontend-development` builds from the approved architecture, content, assets, and design system.
   - `seo-optimization` and `quality-assurance` verify and harden the built site before release.

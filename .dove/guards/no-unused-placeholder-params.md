---
name: "Don't widen existing APIs with unused placeholder parameters"
description: "The user wants new features built on the existing code structure, and an edit that changed an existing function's signature to take a parameter it ignores (commented-out name) was thrown away."
kind: pattern
condition:
  - "\\w[\\w:<>]*[\\s*&]+/\\*\\s*\\w+\\s*\\*/\\s*[,)]"
scope:
  - "tool:edit"
ladder: [rewind, pause]
repeat: "turn"
---
Do not change an existing function's signature to add a parameter that is left unused (`/*name*/`). Build on the current structure: only add a parameter in the same change that actually uses it, or leave the API as it is.

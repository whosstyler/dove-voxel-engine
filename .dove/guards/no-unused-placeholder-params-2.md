---
name: "Don't add unused placeholder parameters"
description: "The user discarded an edit that added an unused, commented-out parameter to HudRenderer::Render as a stub for another work item."
kind: pattern
condition:
  - "/\\*[^*]*(drawn by|handled by|done by|owned by|belongs to|for) (the )?[A-Za-z ]*(work item|task|ticket|later|another)[^*]*\\*/"
scope:
  - "tool:edit"
ladder: [rewind, pause]
repeat: "turn"
---
Don't add unused placeholder parameters or stub signatures for work owned by another task. Leave the function signature alone unless your own change uses the new parameter.

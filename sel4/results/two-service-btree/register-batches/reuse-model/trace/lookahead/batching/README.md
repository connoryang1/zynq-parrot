# Does the queue-scan gain survive ordinary IPC batching?

Use 32 windows of 256 consecutive requests. Take the middle 256 requests of each successive block of 31,250 in the pinned million-request sample. Use the same three worker hash assignments as the original trace study. Fix window selection before inspecting these samples or timing them. Count each underlying request once per assignment.

Run four complete policies in the same seL4 guest. Both transports process either one key per call or up to four adjacent keys for the same worker in registers. Preserve request order. At the beginning of a visit the protected policy binds only if at least eight *service calls* are already available after batching. At width four this requires at least 29 keys. Include grouping, scanning, binding, release and value checks. All requests in each window are ready. Compare each protected policy with ordinary IPC at its own width. Compare the batched routes with scalar IPC as a secondary result.

For each placement, boot and pass, sum cycles across its 32 windows before calculating a ratio. Report results separately for the three placements. Three boots repeat the same guest with forward and reverse pass orders. The windows share object IDs across placements, so treat these as alternative mappings of one sample. Timing covers immediate service of warm reads on one core.

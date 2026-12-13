# RIPlib verification checkpoint · 2026-12-12

## Findings since D-45

- D-46 located readers for font masks 4 and 8. D-49 followed the calls to two line decorations. RIPlib now accumulates eligible attributes and ignores updates on the system font. Its four stroke effects remain available as local extensions.
- D-47 through D-50 document the dormant grid, counted header records, font geometry and installed help. See the [driver record](spec/12-dll-provenance.md) and [terminal comparison](riptel-help/PARITY.md).
- D-51 applies the shared drawing bounds and adds optional caller-owned offscreen storage. See the [port contract](spec/05-level2-ports.md) and [replay results](crosswalk-audit.md).

## Evidence limits

The fixtures establish dispatch, selected state transitions and drawing calls.
They leave the original rasterization, full reset side effects, shared-origin
icon capture and any additional readers for attribute masks 1 and 2 unresolved.
The [divergence register](spec/14-divergence-register.md) tracks those limits.
Rebuild embedders with matching headers before testing a new library archive.

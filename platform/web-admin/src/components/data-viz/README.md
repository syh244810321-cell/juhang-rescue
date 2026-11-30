# Data visualization implementation plan

The admin app currently depends only on Vue and the AMap loader. Small dashboard visuals should therefore use reusable Vue components built with semantic HTML, CSS and inline SVG instead of adding a chart runtime immediately.

## Existing data mappings

| Existing state | Suggested visualization | Empty state |
| --- | --- | --- |
| `deviceRows` | online/delayed/offline donut; health table; vital-sign mini bars | No device reports |
| `events`, `openEvents` | 7-day trend; severity distribution; recent-event table | No event data |
| `dispatches` | status stacked bar; task table | No dispatch tasks |
| `guidances` | delivery-status distribution; message table | No guidance messages |
| `geofences` | type counts; active-fence table | No geofences |
| `trackPoints` | distance/time summary and map polyline | No track data |

## Reusable component boundaries

1. `MetricCard`: value, label, trend and icon slots.
2. `MiniBarChart`: category/value props; native CSS bars; zero baseline.
3. `TrendChart`: native SVG polyline/area; timestamp and value accessors.
4. `StatusDonut`: SVG circles using calculated dash arrays; legend slot.
5. `DataTable`: semantic table, column definitions, sorting callback and empty slot.
6. `ChartEmptyState`: consistent no-data message without generated placeholder values.

All values must be derived from current API responses or computed state. Components must render an explicit empty state when the source array is empty and must never ship sample values as production data.

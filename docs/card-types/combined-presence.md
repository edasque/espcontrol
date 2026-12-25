# Combined Presence Card

The Combined Presence card shows up to four people on a single tile, so you can see who is home at a glance without spending one tile per person. Tap it to see when each person last arrived and last left.

## What it shows

- **One badge per person.** A badge holds the person's short name (the first one or two letters of the name you give it).
  - **Home:** a filled badge in the card's accent colour, with a soft glow.
  - **Away:** a thin outline.
  - **Unavailable or unknown:** a faint dashed outline.
- **Badge layout:** one person gets a large centred badge, two sit side by side, three form a triangle and four form a square.
- **Bottom line:** your label, if you set one. Otherwise an automatic summary: **All home**, **2 home** or **Nobody home**. When no one's state is known (for example while Home Assistant is disconnected) it shows **--** rather than guessing.

## Settings

| Setting | What to enter |
|---|---|
| Sensors | Up to four presence entities, separated by commas, e.g. `person.alex,person.sam`. Switches, binary sensors, input booleans, persons and device trackers all work. Extra entries beyond four are ignored. |
| Names | Short names in the same order as the sensors, separated by commas, e.g. `Alex,Sam`. A missing name falls back to the first letter of the entity. |
| Label (optional) | Replaces the automatic summary. |

A person counts as home when their entity is `on`, `home` or `detected`.

## Last arrived and last left

Tapping the card opens a panel with one row per person: their badge, name, **Home** or **Away**, and when they last **arrived** and **left**. Recent times show as a clock time, yesterday as **yest.**, the last week as a weekday, and anything older as a date.

The panel reads these times from two Home Assistant helpers per person, named after the presence entity. For a presence entity `<domain>.<name>`:

- `input_datetime.<name>_last_arrived`
- `input_datetime.<name>_last_away`

For example, `person.alex` uses `input_datetime.alex_last_arrived` and `input_datetime.alex_last_away`. Create them in Home Assistant under **Settings → Devices & services → Helpers → Date and/or time** with **Date and time** selected. If a helper doesn't exist yet, the panel shows **—** for that time; the card itself works without them.

### Example automation

This automation records real on/off changes for two switch-based presence entities. Changes to or from `unavailable` are ignored, so a sensor dropping out doesn't count as leaving.

```yaml
alias: Presence history for ESPControl
mode: queued
triggers:
  - trigger: state
    entity_id:
      - switch.alex_presence
      - switch.sam_presence
    from: "off"
    to: "on"
    id: arrived
  - trigger: state
    entity_id:
      - switch.alex_presence
      - switch.sam_presence
    from: "on"
    to: "off"
    id: away
actions:
  - action: input_datetime.set_datetime
    target:
      entity_id: >-
        input_datetime.{{ trigger.entity_id.split('.')[1] }}_last_{{ trigger.id }}
    data:
      datetime: "{{ now().strftime('%Y-%m-%d %H:%M:%S') }}"
```

For `person` or `device_tracker` entities, use `home` and `not_home` instead of `on` and `off`.

Times start appearing after the first change once the helpers exist; there is no backfill from history.

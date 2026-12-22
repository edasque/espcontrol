import {
    cardContractAllowInSubpage,
    cardContractCardLabel,
    cardContractDefaultConfig,
    cardContractDomains,
    cardContractHidden,
    cardContractPickerKey,
} from "../generated/card_contract";
import { configOptionValue, setConfigOptionValue } from "../model/config_primitives";
import { COMBINED_PRESENCE_NAMES_OPTION } from "../application/config_option_core";
import type { CardRegistry, CardUiServices } from "../application/card_registry";
import type { ControlsFieldsFeature } from "../application/controls_fields";

// Matches combined_presence::MAX_PEOPLE in the firmware.
export const COMBINED_PRESENCE_MAX_PEOPLE = 4;

// The first four non-blank, trimmed entities, as the panel shows them.
export function combinedPresenceEntities(b: any): string[] {
    const out: string[] = [];
    for (const part of String((b && b.entity) || "").split(",")) {
        const entity = part.trim();
        if (!entity) continue;
        out.push(entity);
        if (out.length >= COMBINED_PRESENCE_MAX_PEOPLE) break;
    }
    return out;
}

export function combinedPresenceNames(b: any): string {
    return configOptionValue(b && b.options, COMBINED_PRESENCE_NAMES_OPTION);
}

// Names are stored comma-separated inside one option; setConfigOptionValue
// percent-encodes the commas so the option list still splits correctly.
export function setCombinedPresenceNames(b: any, names: any): string {
    if (!b) return "";
    const normalized = String(names || "")
        .split(",")
        .map(function (name) { return name.trim(); })
        .join(",")
        .replace(/,+$/, "");
    b.options = setConfigOptionValue(b.options || "", COMBINED_PRESENCE_NAMES_OPTION, normalized);
    return b.options;
}

// Badge text: the first two characters of the name, or the upper-cased first
// letter of the entity's object id.
export function combinedPresenceBadgeText(name: string, entity: string): string {
    const trimmed = String(name || "").trim();
    if (trimmed) return Array.from(trimmed).slice(0, 2).join("");
    const dot = entity.indexOf(".");
    const object = dot >= 0 ? entity.substring(dot + 1) : entity;
    return object ? object.charAt(0).toUpperCase() : "?";
}

type Slot = { cx: number; cy: number; r: number };

// Mirrors combined_presence::badge_layout for a square tile.
function badgeLayout(n: number, w: number, h: number): Slot[] {
    const ch = h * 0.78;
    const m = Math.min(w, h);
    if (n <= 1) return [{ cx: w / 2, cy: ch / 2, r: Math.min(0.30 * m, 0.42 * ch, 0.42 * w) }];
    if (n === 2) {
        const r = Math.min(0.22 * w, 0.40 * ch);
        return [{ cx: w / 4, cy: ch / 2, r: r }, { cx: 3 * w / 4, cy: ch / 2, r: r }];
    }
    const r = Math.min(0.18 * m, 0.22 * ch, 0.19 * w);
    const top = 0.27 * ch, bottom = 0.73 * ch;
    const left = w / 2 - 0.2 * w, right = w / 2 + 0.2 * w;
    const slots = [{ cx: left, cy: top, r: r }, { cx: right, cy: top, r: r }];
    if (n === 3) slots.push({ cx: w / 2, cy: bottom, r: r });
    else slots.push({ cx: left, cy: bottom, r: r }, { cx: right, cy: bottom, r: r });
    return slots;
}

// Sample states for the preview: home, away, home, unavailable.
const PREVIEW_STATES = ["home", "away", "home", "unavailable"];

function previewBadgesSvg(b: any, helpers: any): string {
    let entities = combinedPresenceEntities(b);
    if (!entities.length) entities = ["person.a", "person.b", "person.c"];
    const names = combinedPresenceNames(b).split(",");
    const slots = badgeLayout(entities.length, 100, 100);
    let svg = '<svg class="sp-combined-presence-badges" viewBox="0 0 100 78" preserveAspectRatio="xMidYMid meet" aria-hidden="true">';
    slots.forEach(function (slot, index) {
        const state = PREVIEW_STATES[index] || "away";
        // Measure the raw badge text: escaping would make "&" count as five characters.
        const raw = combinedPresenceBadgeText(names[index] || "", entities[index] || "");
        const text = helpers.escHtml(raw);
        const fontSize = (slot.r * (Array.from(raw).length > 1 ? 0.8 : 1.0)).toFixed(1);
        const cx = slot.cx.toFixed(1), cy = slot.cy.toFixed(1), r = slot.r.toFixed(1);
        if (state === "home") {
            svg += '<circle cx="' + cx + '" cy="' + cy + '" r="' + (slot.r + 2).toFixed(1) +
                '" fill="none" stroke="var(--accent)" stroke-width="1.5" opacity="0.4"/>';
            svg += '<circle cx="' + cx + '" cy="' + cy + '" r="' + r + '" fill="var(--accent)"/>';
            svg += '<text x="' + cx + '" y="' + cy + '" font-size="' + fontSize +
                '" font-weight="600" text-anchor="middle" dominant-baseline="central" fill="var(--bg)">' + text + '</text>';
        } else {
            const dashed = state === "unavailable";
            svg += '<circle cx="' + cx + '" cy="' + cy + '" r="' + (slot.r - 0.5).toFixed(1) +
                '" fill="none" stroke="var(--text3)" stroke-width="1"' + (dashed ? ' stroke-dasharray="3 3" opacity="0.6"' : "") + '/>';
            svg += '<text x="' + cx + '" y="' + cy + '" font-size="' + fontSize +
                '" text-anchor="middle" dominant-baseline="central" fill="var(--text2)"' + (dashed ? ' opacity="0.6"' : "") + '>' + text + '</text>';
        }
    });
    return svg + "</svg>";
}

function previewSummary(b: any): string {
    let count = combinedPresenceEntities(b).length || 3;
    let home = 0, known = 0;
    for (let i = 0; i < count; i++) {
        const state = PREVIEW_STATES[i] || "away";
        if (state === "unavailable") continue;
        known++;
        if (state === "home") home++;
    }
    if (!known) return "--";
    if (home === 0) return "Nobody home";
    if (home === count) return "All home";
    return home + " home";
}

function normalizeCombinedPresenceConfig(b: any): void {
    if (!b) return;
    b.sensor = "";
    b.unit = "";
    b.precision = "";
    if (!b.icon) b.icon = "Account";
    if (!b.icon_on) b.icon_on = "Auto";
    setCombinedPresenceNames(b, combinedPresenceNames(b));
}

export function registerCombinedPresenceCardTypes(registry: CardRegistry, fields: ControlsFieldsFeature, cardUi: CardUiServices): void {
    const { cardBadgeLabelHtml } = fields;
    const { renderPreview } = cardUi;

    const COMBINED_PRESENCE_CARD_METADATA: any = {
        entity: {
            label: "Sensors",
            idSuffix: "entity",
            placeholder: "e.g. person.alex,person.sam (up to 4, comma-separated)",
            domains: function () { return cardContractDomains("combined_presence"); },
            bindName: "entity",
            rerender: true,
            requiredMessage: "Add at least one presence entity before saving.",
        },
    };

    registry.register("combined_presence", {
        label: function () { return cardContractCardLabel("combined_presence"); },
        allowInSubpage: function () { return cardContractAllowInSubpage("combined_presence"); },
        pickerKey: function () { return cardContractPickerKey("combined_presence"); },
        hidden: function () { return cardContractHidden("combined_presence"); },
        hideLabel: true,
        labelPlaceholder: "e.g. Family",
        defaultConfig: function () { return cardContractDefaultConfig("combined_presence"); },
        cardMetadata: COMBINED_PRESENCE_CARD_METADATA,
        normalizeConfig: normalizeCombinedPresenceConfig,
        renderPreview: function (b: any, helpers: any) {
            return {
                buttonClass: "sp-combined-presence-card",
                iconHtml: previewBadgesSvg(b, helpers),
                labelHtml: cardBadgeLabelHtml(helpers, b.label || previewSummary(b), null),
            };
        },
        onSelect: function (b: any) {
            b.entity = "";
            b.label = "";
            b.sensor = "";
            b.unit = "";
            b.precision = "";
            b.icon = "Account";
            b.icon_on = "Auto";
            b.options = "";
        },
        renderSettings: function (panel: any, b: any, _slot: any, helpers: any) {
            b.sensor = "";
            b.unit = "";
            b.precision = "";

            helpers.renderCardEntityField(panel, b, helpers, COMBINED_PRESENCE_CARD_METADATA);

            const namesId = helpers.idPrefix + "combined-presence-names";
            const namesInput = document.createElement("input");
            namesInput.type = "text";
            namesInput.className = "sp-input";
            namesInput.id = namesId;
            namesInput.placeholder = "e.g. Alex,Sam (same order as the sensors)";
            namesInput.value = combinedPresenceNames(b);
            const namesField = helpers.fieldWithControl("Names", namesId, namesInput);
            function commitNames() {
                if (combinedPresenceNames(b) === namesInput.value.trim()) return;
                setCombinedPresenceNames(b, namesInput.value);
                helpers.saveField("options", b.options);
                renderPreview();
            }
            namesInput.addEventListener("change", commitNames);
            namesInput.addEventListener("blur", commitNames);
            namesInput.addEventListener("keydown", function (e: any) {
                if (e.key === "Enter") { commitNames(); namesInput.blur(); }
            });
            panel.appendChild(namesField);

            helpers.renderCardTextField(panel, b, helpers, {
                label: "Label (optional)",
                idSuffix: "label",
                field: "label",
                placeholder: "Automatic summary",
                rerender: true,
            });
        },
    });
}

import {
    cardContractAllowInSubpage,
    cardContractCardLabel,
    cardContractDefaultConfig,
    cardContractDomains,
    cardContractHidden,
    cardContractPickerKey,
} from "../generated/card_contract";
import { configOptionValue, setConfigOptionValue } from "../model/config_primitives";
import {
    HA_CALENDAR_DISPLAY_MODE_OPTION,
    HA_CALENDAR_MODAL_LAYOUT_OPTION,
    HA_CALENDAR_URGENT_MINUTES_OPTION,
} from "../application/config_option_core";
import type { CardRegistry, CardUiServices } from "../application/card_registry";
import type { ControlsFieldsFeature } from "../application/controls_fields";

const HA_CALENDAR_MINUTE_OPTIONS: ReadonlyArray<[string, string]> = [
    ["1", "1m"],
    ["2", "2m"],
    ["3", "3m"],
    ["5", "5m"],
    ["10", "10m"],
];

export function haCalendarDisplayMode(b: any): string {
    const value = configOptionValue(b && b.options, HA_CALENDAR_DISPLAY_MODE_OPTION);
    return value === "current" ? "current" : "";
}

export function setHaCalendarDisplayMode(b: any, mode: any): string {
    if (!b) return "";
    const normalized = mode === "current" ? "current" : "";
    b.options = setConfigOptionValue(b.options || "", HA_CALENDAR_DISPLAY_MODE_OPTION, normalized);
    return b.options;
}

export function haCalendarModalLayout(b: any): string {
    const value = configOptionValue(b && b.options, HA_CALENDAR_MODAL_LAYOUT_OPTION);
    return value === "column" ? "column" : "";
}

export function setHaCalendarModalLayout(b: any, layout: any): string {
    if (!b) return "";
    const normalized = layout === "column" ? "column" : "";
    b.options = setConfigOptionValue(b.options || "", HA_CALENDAR_MODAL_LAYOUT_OPTION, normalized);
    return b.options;
}

export function normalizeHaCalendarUrgentMinutes(value: any): number {
    let parsed = parseInt(value, 10);
    if (!Number.isFinite(parsed)) parsed = 5;
    const allowed = [1, 2, 3, 5, 10];
    return allowed.indexOf(parsed) >= 0 ? parsed : 5;
}

export function haCalendarUrgentMinutes(b: any): number {
    return normalizeHaCalendarUrgentMinutes(configOptionValue(b && b.options, HA_CALENDAR_URGENT_MINUTES_OPTION));
}

// Normalises the minutes-before-event option inside a saved options string,
// omitting the default value.
export function normalizeHaCalendarOptions(options: any): string {
    const b = { options: String(options || "") };
    setHaCalendarUrgentMinutes(b, haCalendarUrgentMinutes(b));
    return b.options;
}

export function setHaCalendarUrgentMinutes(b: any, minutes: any): string {
    if (!b) return "";
    const normalized = normalizeHaCalendarUrgentMinutes(minutes);
    b.options = setConfigOptionValue(
        b.options || "",
        HA_CALENDAR_URGENT_MINUTES_OPTION,
        normalized === 5 ? "" : String(normalized),
    );
    return b.options;
}

function normalizeHaCalendarConfig(b: any): void {
    if (!b) return;
    b.sensor = "";
    b.unit = "";
    b.precision = "";
    if (!b.icon) b.icon = "Auto";
    if (!b.icon_on) b.icon_on = "Auto";
    setHaCalendarDisplayMode(b, haCalendarDisplayMode(b));
    setHaCalendarModalLayout(b, haCalendarModalLayout(b));
    setHaCalendarUrgentMinutes(b, haCalendarUrgentMinutes(b));
}

export function registerHaCalendarCardTypes(registry: CardRegistry, fields: ControlsFieldsFeature, cardUi: CardUiServices): void {
    const { cardBadgeLabelHtml, cardSensorPreviewHtml } = fields;
    const { renderPreview } = cardUi;

    const HA_CALENDAR_CARD_METADATA: any = {
        entity: {
            label: "Entity",
            idSuffix: "entity",
            placeholder: "e.g. calendar.my_cal (comma-separated for multiple)",
            domains: function () { return cardContractDomains("ha_calendar"); },
            bindName: "entity",
            rerender: true,
            requiredMessage: "Add at least one calendar entity before saving.",
        },
        displayMode: {
            label: "Display Mode",
            options: [
                ["", "Next"],
                ["current", "Current"],
            ],
        },
        modalLayout: {
            label: "Modal Layout",
            options: [
                ["", "Compact"],
                ["column", "Time Column"],
            ],
        },
        preview: {
            badge: "calendar-clock",
        },
    };

    registry.register("ha_calendar", {
        label: function () { return cardContractCardLabel("ha_calendar"); },
        allowInSubpage: function () { return cardContractAllowInSubpage("ha_calendar"); },
        pickerKey: function () { return cardContractPickerKey("ha_calendar"); },
        hidden: function () { return cardContractHidden("ha_calendar"); },
        hideLabel: true,
        labelPlaceholder: "e.g. Calendar",
        defaultConfig: function () { return cardContractDefaultConfig("ha_calendar"); },
        cardMetadata: HA_CALENDAR_CARD_METADATA,
        normalizeConfig: normalizeHaCalendarConfig,
        renderPreview: function (b: any, helpers: any) {
            // Current mode headlines the ongoing event ("Now"); Next mode counts
            // down to the upcoming event ("47 min"). Give each a distinct preview.
            const current = haCalendarDisplayMode(b) === "current";
            return {
                iconHtml: current
                    ? cardSensorPreviewHtml(b, helpers, "Now", null)
                    : cardSensorPreviewHtml(b, helpers, "47", "min"),
                labelHtml: cardBadgeLabelHtml(helpers, b.label || "Calendar", HA_CALENDAR_CARD_METADATA.preview.badge),
            };
        },
        onSelect: function (b: any) {
            b.entity = "";
            b.label = "";
            b.sensor = "";
            b.unit = "";
            b.precision = "";
            b.icon = "Auto";
            b.icon_on = "Auto";
            b.options = "";
        },
        renderSettings: function (panel: any, b: any, _slot: any, helpers: any) {
            b.sensor = "";
            b.unit = "";
            b.precision = "";

            helpers.renderCardEntityField(panel, b, helpers, HA_CALENDAR_CARD_METADATA);

            helpers.renderCardSegmentControl(panel, b, helpers, {
                segment: Object.assign({}, HA_CALENDAR_CARD_METADATA.displayMode, {
                    value: function () { return haCalendarDisplayMode(b); },
                    onSelect: function (button: any, cardHelpers: any, value: any) {
                        setHaCalendarDisplayMode(button, value);
                        cardHelpers.saveField("options", button.options);
                        renderPreview();
                    },
                }),
            });

            helpers.renderCardSegmentControl(panel, b, helpers, {
                segment: Object.assign({}, HA_CALENDAR_CARD_METADATA.modalLayout, {
                    value: function () { return haCalendarModalLayout(b); },
                    onSelect: function (button: any, cardHelpers: any, value: any) {
                        setHaCalendarModalLayout(button, value);
                        cardHelpers.saveField("options", button.options);
                        renderPreview();
                    },
                }),
            });

            const urgentMinutes = helpers.selectField(
                "Minutes before event",
                helpers.idPrefix + "ha-calendar-urgent-minutes",
                HA_CALENDAR_MINUTE_OPTIONS,
                String(haCalendarUrgentMinutes(b)),
                function (this: any) {
                    setHaCalendarUrgentMinutes(b, this.value);
                    helpers.saveField("options", b.options);
                },
            );
            panel.appendChild(urgentMinutes.field);

            helpers.renderCardTextField(panel, b, helpers, {
                label: "Label (optional)",
                idSuffix: "label",
                field: "label",
                placeholder: "Calendar",
                rerender: true,
            });
        },
    });
}
